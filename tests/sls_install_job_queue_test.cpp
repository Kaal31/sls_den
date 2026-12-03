// Deterministic catalog -> manifest -> authorized install handoff lifecycle test.
// The fake installer records calls, never retrieves or installs game content.
#include "sls/install_job_queue.h"
#include "sls/steam_catalog_search.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
using namespace playden;
static void Check(bool ok,const char* why) {
  if(!ok){std::cerr<<"FAIL: "<<why<<"\n";std::exit(1);}
}
static steam::DepotInfo SyntheticDepot(std::uint32_t id,std::uint64_t gid) {
  steam::DepotInfo depot{};
  depot.id=id;
  depot.manifest_gid=gid;
  return depot;
}
static sls::HandoffRecord SyntheticRecord(
    std::uint32_t app_id,std::string provider,
    const std::vector<steam::DepotInfo>& depots) {
  sls::HandoffRecord record;
  record.app_id=app_id;
  record.status="matched";
  record.provider_id=std::move(provider);
  record.depots=depots;
  return record;
}
static bool AcceptInstall(std::uint32_t,const std::vector<steam::DepotInfo>&,std::string*) {
  return true;
}

// Portable unique temp directory with scoped (RAII) cleanup.
class TemporaryDirectory {
 public:
  TemporaryDirectory() {
    std::error_code ec;
    const auto root=std::filesystem::temp_directory_path(ec);
    if(ec) return;
    static std::atomic<std::uint64_t> sequence{0};
    const auto tid=std::hash<std::thread::id>{}(std::this_thread::get_id());
    for(int attempt=0;attempt<128;++attempt){
      const auto stamp=static_cast<std::uint64_t>(
          std::chrono::steady_clock::now().time_since_epoch().count());
      const auto n=sequence.fetch_add(1,std::memory_order_relaxed);
      auto candidate=root/("sls-iq-"+std::to_string(stamp)+"-"+
                           std::to_string(tid)+"-"+std::to_string(n));
      if(std::filesystem::create_directory(candidate,ec)&&!ec){
        path_=std::move(candidate);
        return;
      }
    }
  }
  TemporaryDirectory(const TemporaryDirectory&)=delete;
  TemporaryDirectory& operator=(const TemporaryDirectory&)=delete;
  TemporaryDirectory(TemporaryDirectory&& other) noexcept : path_(std::move(other.path_)) {
    other.path_.clear();
  }
  TemporaryDirectory& operator=(TemporaryDirectory&& other) noexcept {
    if(this!=&other){Reset();path_=std::move(other.path_);other.path_.clear();}
    return *this;
  }
  ~TemporaryDirectory(){Reset();}
  const std::filesystem::path& path() const {return path_;}
  bool ok() const {return !path_.empty();}
 private:
  void Reset() {
    if(path_.empty()) return;
    std::error_code ec;
    std::filesystem::remove_all(path_,ec);
    path_.clear();
  }
  std::filesystem::path path_;
};

// Duplicate Prepare of the same app_id must not create a second job or
// reset an active/completed one. Distinct app_ids stay independent.
// app_id remains the identity of this handoff model.
static void TestDuplicateIdentifiers() {
  const auto depots_a=std::vector<steam::DepotInfo>{SyntheticDepot(400,111)};
  const auto depots_b=std::vector<steam::DepotInfo>{SyntheticDepot(400,222)};
  const auto first=SyntheticRecord(400,"synthetic-a",depots_a);
  const auto rediscovery=SyntheticRecord(400,"synthetic-b",depots_b);
  sls::HandoffJobQueue queue;
  Check(queue.Prepare(first,depots_a).state==sls::HandoffJobState::Queued,
        "first synthetic prepare queues the job");
  const auto& again=queue.Prepare(rediscovery,depots_b);
  Check(again.state==sls::HandoffJobState::Queued &&
        again.provider_id=="synthetic-a" && again.depots.size()==1 &&
        again.depots[0].manifest_gid==111 && queue.Find(400)==&again,
        "duplicate identifier while queued keeps the original job");
  Check(queue.Submit(400,AcceptInstall) && queue.Progress(400,25,100),
        "queued job can be submitted once");
  Check(queue.Prepare(rediscovery,depots_b).state==sls::HandoffJobState::Downloading &&
        queue.Find(400)->downloaded_bytes==25 && queue.Find(400)->total_bytes==100 &&
        queue.Find(400)->attempts==1 && queue.Find(400)->provider_id=="synthetic-a" &&
        queue.Find(400)->depots[0].manifest_gid==111,
        "duplicate prepare cannot reset an in-flight download");
  Check(queue.Progress(400,100,100) &&
        queue.Prepare(rediscovery,depots_b).state==sls::HandoffJobState::Verifying &&
        queue.Find(400)->downloaded_bytes==100,
        "duplicate prepare cannot leave the verifying state");
  Check(queue.Finish(400,true) &&
        queue.Prepare(rediscovery,depots_b).state==sls::HandoffJobState::Installed &&
        !queue.Submit(400,AcceptInstall) && !queue.Retry(400),
        "duplicate prepare cannot restart an installed job");

  const auto other_depots=std::vector<steam::DepotInfo>{SyntheticDepot(500,333)};
  Check(queue.Prepare(SyntheticRecord(500,"synthetic-c",other_depots),other_depots)
            .state==sls::HandoffJobState::Queued &&
        queue.Find(400)->state==sls::HandoffJobState::Installed &&
        queue.Find(500)->app_id==500 && queue.Find(500)->provider_id=="synthetic-c",
        "a second app id is queued independently of an installed job");
  Check(queue.Find(401)==nullptr,"unknown identifier is not invented");
}

// Confirmed handoff-model contract: Retry works only for Failed jobs.
// An explicitly cancelled job requires a fresh Prepare (Retry is rejected).
// Installed jobs stay terminal here; update/reinstall uses existing flows.
// Cancelling a Failed job is itself terminal; Retry is then unavailable.
static void TestTerminalJobs() {
  const auto depots=std::vector<steam::DepotInfo>{SyntheticDepot(440,444)};
  const auto record=SyntheticRecord(440,"synthetic",depots);
  sls::HandoffJobQueue failed_submit;
  failed_submit.Prepare(record,depots);
  Check(!failed_submit.Submit(440,[](std::uint32_t,const auto&,std::string* error){
          *error="synthetic installer fault";return false;
        }) && failed_submit.Find(440)->state==sls::HandoffJobState::Failed &&
        failed_submit.Find(440)->error=="synthetic installer fault" &&
        failed_submit.Find(440)->attempts==1,
        "rejected submit becomes a failed terminal job");
  Check(!failed_submit.Submit(440,AcceptInstall) &&
        !failed_submit.Progress(440,1,100) && !failed_submit.Finish(440,true) &&
        !failed_submit.Fail(440,"ignored") &&
        failed_submit.Find(440)->state==sls::HandoffJobState::Failed &&
        failed_submit.Find(440)->error=="synthetic installer fault",
        "failed jobs reject submit, progress, finish and fail");
  Check(failed_submit.Retry(440) &&
        failed_submit.Find(440)->state==sls::HandoffJobState::Queued &&
        failed_submit.Find(440)->error.empty() &&
        failed_submit.Find(440)->downloaded_bytes==0 &&
        failed_submit.Find(440)->total_bytes==0 &&
        failed_submit.Find(440)->attempts==1,
        "retry requeues a failed job and keeps the attempt count");
  Check(!failed_submit.Retry(440),"retry is not repeatable once the job is queued");

  sls::HandoffJobQueue failed_progress;
  failed_progress.Prepare(record,depots);
  Check(failed_progress.Submit(440,AcceptInstall) &&
        failed_progress.Progress(440,40,100) &&
        failed_progress.Fail(440,"synthetic transfer fault") &&
        failed_progress.Find(440)->state==sls::HandoffJobState::Failed &&
        failed_progress.Find(440)->error=="synthetic transfer fault" &&
        failed_progress.Find(440)->downloaded_bytes==40,
        "fail during download keeps last progress and becomes terminal");
  // Prepare of a failed job replaces it and clears attempts and progress.
  const auto& replaced=failed_progress.Prepare(record,depots);
  Check(replaced.state==sls::HandoffJobState::Queued && replaced.attempts==0 &&
        replaced.downloaded_bytes==0 && replaced.error.empty(),
        "prepare may replace a failed terminal job");

  sls::HandoffJobQueue failed_verify;
  failed_verify.Prepare(record,depots);
  Check(failed_verify.Submit(440,AcceptInstall) &&
        failed_verify.Progress(440,100,100) &&
        failed_verify.Fail(440,"synthetic verify abort") &&
        failed_verify.Find(440)->state==sls::HandoffJobState::Failed,
        "fail during verify is terminal");
  Check(failed_verify.Retry(440),"failed verify can be retried");

  sls::HandoffJobQueue cancelled_queued;
  cancelled_queued.Prepare(record,depots);
  bool queued_cancel_hook=false;
  Check(cancelled_queued.Cancel(440,[&](std::uint32_t){queued_cancel_hook=true;return true;}) &&
        !queued_cancel_hook &&
        cancelled_queued.Find(440)->state==sls::HandoffJobState::Cancelled,
        "queued cancel does not invoke the active-transfer hook");
  Check(!cancelled_queued.Cancel(440) && !cancelled_queued.Submit(440,AcceptInstall) &&
        !cancelled_queued.Retry(440) && !cancelled_queued.Progress(440,1,100) &&
        !cancelled_queued.Finish(440,true) && !cancelled_queued.Fail(440,"ignored") &&
        cancelled_queued.Find(440)->state==sls::HandoffJobState::Cancelled,
        "cancelled jobs reject cancel, submit, retry, progress, finish and fail");
  Check(cancelled_queued.Prepare(record,depots).state==sls::HandoffJobState::Queued,
        "prepare may replace a cancelled job, unlike retry");

  sls::HandoffJobQueue cancel_failed;
  cancel_failed.Prepare(record,depots);
  Check(!cancel_failed.Submit(440,[](std::uint32_t,const auto&,std::string* error){
          *error="synthetic fault";return false;
        }) && cancel_failed.Cancel(440) &&
        cancel_failed.Find(440)->state==sls::HandoffJobState::Cancelled &&
        !cancel_failed.Retry(440),
        "cancelling a failed job makes retry unavailable");

  sls::HandoffJobQueue installed;
  installed.Prepare(record,depots);
  Check(installed.Submit(440,AcceptInstall) && installed.Progress(440,100,100) &&
        installed.Finish(440,true) && !installed.Cancel(440) &&
        !installed.Retry(440) && !installed.Fail(440,"ignored") &&
        installed.Find(440)->state==sls::HandoffJobState::Installed,
        "installed jobs reject cancel, retry and fail");

  sls::HandoffJobQueue not_active;
  not_active.Prepare(record,depots);
  Check(!not_active.Fail(440,"too early") &&
        not_active.Find(440)->state==sls::HandoffJobState::Queued,
        "fail is rejected before a transfer is active");
}

// Progress must stay monotonic, in range, and only apply while downloading.
static void TestProgressConsistency() {
  const auto depots=std::vector<steam::DepotInfo>{SyntheticDepot(450,555)};
  const auto record=SyntheticRecord(450,"synthetic",depots);
  sls::HandoffJobQueue queue;
  queue.Prepare(record,depots);
  Check(!queue.Progress(450,0,100) && queue.Find(450)->total_bytes==0,
        "progress is rejected while still queued");
  Check(queue.Submit(450,AcceptInstall), "submit starts the download");
  Check(queue.Progress(450,0,100) && queue.Find(450)->downloaded_bytes==0 &&
        queue.Find(450)->total_bytes==100 &&
        queue.Find(450)->state==sls::HandoffJobState::Downloading,
        "zero downloaded of a nonzero total is accepted");
  Check(queue.Progress(450,50,100) && queue.Find(450)->downloaded_bytes==50,
        "forward progress is accepted");
  Check(queue.Progress(450,50,100) && queue.Find(450)->downloaded_bytes==50 &&
        queue.Find(450)->total_bytes==100,
        "repeating the current progress is accepted");
  Check(!queue.Progress(450,49,100) && queue.Find(450)->downloaded_bytes==50,
        "a decrease in downloaded bytes is rejected");
  Check(!queue.Progress(450,101,100) && queue.Find(450)->downloaded_bytes==50,
        "downloaded bytes above total are rejected");
  Check(!queue.Progress(450,50,0) && queue.Find(450)->total_bytes==100,
        "a zero total is rejected");
  Check(queue.Progress(450,100,100) &&
        queue.Find(450)->state==sls::HandoffJobState::Verifying &&
        queue.Find(450)->downloaded_bytes==100,
        "completing the total transitions to verifying");
  Check(!queue.Progress(450,100,100) &&
        queue.Find(450)->state==sls::HandoffJobState::Verifying,
        "progress is rejected once verifying");
  Check(!queue.Progress(451,10,100),"progress on an unknown job is rejected");

  // Confirmed contract: legitimate total-byte corrections from the native
  // installer are allowed if progress stays monotonic and within the new total.
  // A provisional estimate is not frozen.
  sls::HandoffJobQueue totals;
  totals.Prepare(record,depots);
  Check(totals.Submit(450,AcceptInstall) && totals.Progress(450,50,100) &&
        totals.Progress(450,60,200) && totals.Find(450)->total_bytes==200 &&
        totals.Find(450)->downloaded_bytes==60 &&
        totals.Find(450)->state==sls::HandoffJobState::Downloading,
        "current queue allows a later larger total while bytes stay monotonic");
}

// Repeated operations on the same job must be idempotent or rejected
// without inventing extra installer submissions or state changes.
static void TestRepeatOperations() {
  const auto depots=std::vector<steam::DepotInfo>{SyntheticDepot(460,666)};
  const auto record=SyntheticRecord(460,"synthetic",depots);
  sls::HandoffJobQueue queue;
  queue.Prepare(record,depots);
  int submits=0;
  const auto installer=[&](std::uint32_t,const auto&,std::string*){
    ++submits;return true;
  };
  Check(queue.Submit(460,installer) && !queue.Submit(460,installer) && submits==1 &&
        queue.Find(460)->attempts==1 &&
        queue.Find(460)->state==sls::HandoffJobState::Downloading,
        "duplicate submit does not call the installer again");
  Check(queue.Progress(460,100,100) && queue.Finish(460,true) &&
        !queue.Finish(460,true) && !queue.Finish(460,false,"ignored") &&
        queue.Find(460)->state==sls::HandoffJobState::Installed &&
        queue.Find(460)->error.empty(),
        "duplicate finish cannot leave the installed state");

  sls::HandoffJobQueue retries;
  retries.Prepare(record,depots);
  Check(!retries.Submit(460,[](std::uint32_t,const auto&,std::string* error){
          *error="synthetic fault";return false;
        }) && retries.Retry(460) && !retries.Retry(460) &&
        retries.Find(460)->state==sls::HandoffJobState::Queued,
        "retry is rejected once the failed job is already requeued");

  sls::HandoffJobQueue verify_cancel;
  verify_cancel.Prepare(record,depots);
  int cancels=0;
  Check(verify_cancel.Submit(460,AcceptInstall) &&
        verify_cancel.Progress(460,100,100) &&
        verify_cancel.Cancel(460,[&](std::uint32_t app){++cancels;return app==460;}) &&
        !verify_cancel.Cancel(460,[&](std::uint32_t){++cancels;return true;}) &&
        cancels==1 &&
        verify_cancel.Find(460)->state==sls::HandoffJobState::Cancelled,
        "acknowledged cancel of a verifying job is not repeatable");
  Check(!queue.Submit(0,AcceptInstall) && !queue.Cancel(0) && !queue.Retry(0) &&
        !queue.Finish(0,true) && !queue.Fail(0,"ignored"),
        "unknown identifiers do not create jobs");
  Check(!queue.Submit(460,{}) && queue.Find(460)->state==sls::HandoffJobState::Installed,
        "an empty installer callback is rejected");
}

// HandoffJobQueue has no independent persistent snapshot subsystem.
// A synthetic file records an interrupted job for documentation only; a
// fresh queue must not restore it. Native restart recovery is separate.
static void TestInterruptedActiveSnapshot() {
  const auto depots=std::vector<steam::DepotInfo>{SyntheticDepot(470,777)};
  const auto record=SyntheticRecord(470,"synthetic-persist",depots);
  sls::HandoffJob snapshot{};
  {
    sls::HandoffJobQueue live;
    live.Prepare(record,depots);
    Check(live.Submit(470,AcceptInstall) && live.Progress(470,75,200),
          "synthetic in-flight job reaches a mid-download state");
    snapshot=*live.Find(470);
  }
  Check(snapshot.state==sls::HandoffJobState::Downloading &&
        snapshot.downloaded_bytes==75 && snapshot.total_bytes==200 &&
        snapshot.attempts==1,"in-memory copy retains interrupted progress");

  TemporaryDirectory directory;
  Check(directory.ok(),"synthetic snapshot uses a unique portable temp dir");
  const auto file=directory.path()/"interrupted-job.txt";
  {
    std::ofstream out(file);
    Check(static_cast<bool>(out),"synthetic snapshot file opens");
    out<<"app_id="<<snapshot.app_id<<"\n";
    out<<"provider="<<snapshot.provider_id<<"\n";
    out<<"state=Downloading\n";
    out<<"downloaded="<<snapshot.downloaded_bytes<<"\n";
    out<<"total="<<snapshot.total_bytes<<"\n";
    out<<"attempts="<<snapshot.attempts<<"\n";
    out<<"depot_id="<<snapshot.depots[0].id<<"\n";
    out<<"depot_gid="<<*snapshot.depots[0].manifest_gid<<"\n";
    Check(static_cast<bool>(out),"synthetic snapshot file writes");
  }
  std::ifstream in(file);
  std::string line;
  std::vector<std::string> lines;
  while(std::getline(in,line)) lines.push_back(line);
  Check(lines.size()==8 && lines[0]=="app_id=470" &&
        lines[3]=="downloaded=75" && lines[4]=="total=200" &&
        lines[5]=="attempts=1" && lines[7]=="depot_gid=777",
        "fake persisted snapshot round-trips interrupted job fields");

  sls::HandoffJobQueue recovered;
  Check(recovered.Find(470)==nullptr,
        "a new queue does not contain the interrupted job");
  const auto& prepared=recovered.Prepare(record,depots);
  Check(prepared.state==sls::HandoffJobState::Queued &&
        prepared.downloaded_bytes==0 && prepared.total_bytes==0 &&
        prepared.attempts==0,
        "re-prepare after a restart starts a fresh queued job, not restored progress");
}

static void RunInstallQueueRegressions() {
  TestDuplicateIdentifiers();
  TestTerminalJobs();
  TestProgressConsistency();
  TestRepeatOperations();
  TestInterruptedActiveSnapshot();
}

int main(){
  sls::SteamCatalogPage catalog;
  Check(sls::ParseSteamStoreSearchResponse(
    R"({"total_count":1,"results_html":"<a data-ds-appid=\"620\"><span class=\"title\">Portal 2</span></a>"})",
    &catalog) && catalog.titles.size()==1 && catalog.titles[0].app_id==620,
    "public Steam-wide catalog returns an unowned search entry");
  const std::vector<sls::Source> sources{
    {"down","Unavailable","https://down.example/{appid}.lua",true},
    {"up","Available","https://up.example/{appid}.lua",true}};
  int fetches=0;
  const auto fetch=[&](const std::string& url,std::string* payload,std::string*){
    ++fetches;
    if(url.find("down.example")!=std::string::npos)return false;
    *payload=R"(addappid(620)
setManifestid(620, "999999")
)";
    return true;
  };
  sls::HandoffJobQueue queue;
  // A catalog title and available SLS metadata alone never authorize installation.
  const auto no_license=sls::ResolveInstallHandoff(620,sources,fetch,{});
  Check(no_license.resolution.ok && no_license.depots.empty() &&
        queue.Prepare({620,no_license.status,no_license.resolution.source_id,
                       no_license.depots},{}).state==
          sls::HandoffJobState::AwaitingAuthorization,
        "unowned public result remains awaiting authorization");
  int installs=0;
  Check(!queue.Submit(620,[&](std::uint32_t,const auto&,std::string*){
      ++installs;return true;
    }) && installs==0,"unlicensed catalog game cannot reach installer");
  steam::DepotInfo depot{};
  depot.id=620;depot.manifest_gid=123456;
  std::vector<steam::DepotInfo> licensed{depot};
  sls::HandoffRecord recorded;
  const auto authorized=sls::ResolveInstallHandoff(620,sources,fetch,licensed,
    [&](const auto& x){recorded=x;});
  Check(authorized.status=="matched" && recorded.depots.size()==1 &&
        recorded.depots[0].manifest_gid==123456 &&
        authorized.resolution.metadata.depots[0].manifest_gid==999999,
        "Steam-authorized manifest GID overrides third-party metadata");
  auto& initial=queue.Prepare(recorded,licensed);
  Check(initial.state==sls::HandoffJobState::Queued &&
        initial.depots[0].manifest_gid==123456,
        "verified handoff creates queued install job");
  sls::HandoffRecord forged=recorded;
  forged.depots[0].manifest_gid=999999;
  sls::HandoffJobQueue forbidden;
  Check(forbidden.Prepare(forged,licensed).state==
          sls::HandoffJobState::AwaitingAuthorization,
        "forged source-provided GID cannot create authorized install");
  std::string last_error;
  bool fail_once=true;
  const auto installer=[&](std::uint32_t app,const auto& depots,std::string* error){
    ++installs;
    Check(app==620 && depots.size()==1 && depots[0].manifest_gid==123456,
          "installer receives only Steam-approved depot plan");
    if(fail_once){fail_once=false;*error="temporary storage outage";return false;}
    return true;
  };
  Check(!queue.Submit(620,installer) &&
        queue.Find(620)->state==sls::HandoffJobState::Failed &&
        queue.Find(620)->error=="temporary storage outage",
        "installer rejection becomes a failed job");
  Check(queue.Retry(620) && queue.Submit(620,installer) &&
        queue.Find(620)->state==sls::HandoffJobState::Downloading &&
        queue.Find(620)->attempts==2,
        "failed job retry queues exactly one new submission");
  Check(queue.Prepare(recorded,licensed).state==sls::HandoffJobState::Downloading,
        "source re-discovery cannot reset in-flight download");
  sls::HandoffJobQueue active_cancel;
  active_cancel.Prepare(recorded,licensed);
  Check(active_cancel.Submit(620,[&](std::uint32_t,const auto&,std::string*) {
      return true;
    }) &&
        !active_cancel.Cancel(620) &&
        active_cancel.Find(620)->state==sls::HandoffJobState::Downloading,
        "active transfer cannot be marked cancelled without adapter acknowledgement");
  bool cancel_called=false;
  Check(active_cancel.Cancel(620,[&](std::uint32_t app) {
      cancel_called=true;return app==620;
    }) && cancel_called &&
        active_cancel.Find(620)->state==sls::HandoffJobState::Cancelled,
        "acknowledged cancellation stops an active transfer");
  Check(queue.Progress(620,50,100) && !queue.Progress(620,40,100) &&
        queue.Progress(620,100,100) &&
        queue.Find(620)->state==sls::HandoffJobState::Verifying,
        "progress monotonicity and verify transition");
  Check(queue.Finish(620,false,"checksum mismatch") &&
        queue.Find(620)->state==sls::HandoffJobState::Failed,
        "verification failure visible to queue");
  Check(queue.Retry(620) && queue.Submit(620,installer) &&
        queue.Progress(620,100,100) && queue.Finish(620,true) &&
        queue.Find(620)->state==sls::HandoffJobState::Installed &&
        !queue.Cancel(620),"successful re-verification creates installed job");
  sls::HandoffJobQueue cancellation;
  cancellation.Prepare(recorded,licensed);
  Check(cancellation.Cancel(620) &&
        !cancellation.Submit(620,installer) &&
        cancellation.Find(620)->state==sls::HandoffJobState::Cancelled,
        "queued cancellation cannot submit files");
  Check(fetches==4 && installs==3,
        "fallback and retry do not duplicate unrelated installer submissions");
  RunInstallQueueRegressions();
  std::cout<<"PASS: Steam-wide catalog to authorization-gated job, retry, progress, verify and cancel\n";
  std::cout<<"PASS: install queue duplicate, terminal, progress, repeat and snapshot regressions\n";
}
