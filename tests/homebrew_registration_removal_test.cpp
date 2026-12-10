// homebrew_registration_removal_test.cpp - Registration removal during active operations.
// Copyright (c) 2026 Playden contributors
// SPDX-License-Identifier: MIT
//
// Phase 1.3 regression coverage for "Remove from Lua Den" (the library's `remove-added-N`
// row, action `added-game-remove`). Every case drives the LIVE model through the controls a
// player has (click-row:/focus:+cross, the search editor, text/done); `route:` actions are
// simulation-only and are never used. Discovery and native install state are injected
// snapshots (UpdateAddedGameDiscovery / UpdateAddedGameSourceStatus / UpdateInstalls);
// nothing touches the network, a real install service, or any real game files.
//
// Contract under test: removing a registration unregisters it and nothing else. It must not
// cancel, pause, dismiss, uninstall or delete independently managed content, must survive a
// restart, and a late discovery result must neither resurrect nor re-populate a registration.
#include "homebrew/simulation.hpp"
#include "library/store.h"
#include "sls/added_game_registry.h"
#include "sls/manifest_metadata.h"
#include "sls/source_resolver.h"
#include "sls/steam_catalog_search.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
using playden::GameId;
using playden::GameSummary;
using playden::homebrew::AuthState;
using playden::homebrew::JobState;
using playden::homebrew::LiveCompletedDownload;
using playden::homebrew::LiveInstalledGame;
using playden::homebrew::LiveInstallJob;
using playden::homebrew::ModelMode;
using playden::homebrew::Route;
using playden::homebrew::Simulation;
using playden::sls::AddedGameRegistry;

constexpr std::uint32_t kA = 910001;  // synthetic app ids; none is a real Steam title
constexpr std::uint32_t kB = 910002;
constexpr std::uint32_t kC = 910003;

void check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

std::string key(const char* prefix, std::uint32_t app) { return prefix + std::to_string(app); }

struct Sandbox {
    fs::path dir;
    explicit Sandbox(const char* name) {
        const auto nonce = std::chrono::steady_clock::now().time_since_epoch().count();
        dir = fs::temp_directory_path() / (std::string("playden-registration-removal-") + name + "-" +
                                           std::to_string(nonce));
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
    }
    ~Sandbox() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    Sandbox(const Sandbox&) = delete;
    Sandbox& operator=(const Sandbox&) = delete;
    fs::path prefs() const { return dir / "sources.ini"; }
    // Seeds the persisted registry as an earlier run would have left it.
    void seed(const std::vector<std::pair<std::uint32_t, const char*>>& games) const {
        AddedGameRegistry registry;
        for (const auto& [app, title] : games) check(registry.Upsert(app, title), "seed registration");
        check(registry.Save(dir), "seed registry saved");
    }
    std::vector<std::uint32_t> persisted() const {
        AddedGameRegistry registry;
        check(registry.Load(dir), "registry loads from disk");
        std::vector<std::uint32_t> ids;
        for (const auto& [app, record] : registry.entries()) ids.push_back(app);
        return ids;
    }
    AddedGameRegistry persisted_registry() const {
        AddedGameRegistry registry;
        check(registry.Load(dir), "registry loads from disk");
        return registry;
    }
    std::string registry_bytes() const {
        std::ifstream in(dir / "added-games-v3.txt", std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
};

const playden::homebrew::ViewRow* find_row(const Simulation& model, const std::string& row_key) {
    const auto& rows = model.view().rows;
    const auto found = std::find_if(rows.begin(), rows.end(), [&](const auto& r) { return r.key == row_key; });
    return found == rows.end() ? nullptr : &*found;
}
bool has_row(const Simulation& model, const std::string& row_key) { return find_row(model, row_key) != nullptr; }
bool registered_in_ui(const Simulation& model, std::uint32_t app) {
    return has_row(model, key("added-game-", app)) || has_row(model, key("remove-added-", app));
}
std::string subtitle(const Simulation& model, const std::string& row_key) {
    const auto* row = find_row(model, row_key);
    return row ? row->subtitle : std::string("<missing row>");
}

// A live model on the real library screen, reached the way a player gets there.
Simulation open_library(const Sandbox& box) {
    Simulation model({}, {}, ModelMode::Live);
    model.SetSlsSourcePreferencePath(box.prefs());
    check(model.action("click-row:startup-skip"), "skip startup connect");
    check(model.action("click-row:home-library"), "open Library from Home");
    check(model.state().navigation.route == Route::Library, "Library is open");
    return model;
}

// Everything a registration removal could wrongly have asked the native services to do.
struct NativeRequests {
    std::size_t install = 0, cloud = 0, prepare = 0, play = 0, imports = 0, kept_delete = 0, maintenance = 0,
                prepare_next = 0, prepared_dismissals = 0;
    bool prepared_clear = false, runtime_cleanup = false;
    std::vector<playden::homebrew::InstallRequestKind> install_kinds;
    bool any() const {
        return install || cloud || prepare || play || imports || kept_delete || maintenance || prepare_next ||
               prepared_dismissals || prepared_clear || runtime_cleanup;
    }
};
NativeRequests drain_native_requests(Simulation& model) {
    NativeRequests out;
    const auto install = model.TakeInstallRequests();
    out.install = install.size();
    for (const auto& request : install) out.install_kinds.push_back(request.kind);
    out.cloud = model.TakeCloudRequests().size();
    out.prepare = model.TakeRuntimePrepareRequests().size();
    out.play = model.TakeRuntimePlayRequests().size();
    out.imports = model.TakeImportRequests().size();
    out.kept_delete = model.TakeKeptDeleteRequests().size();
    out.maintenance = model.TakeMaintenanceRequests().size();
    out.prepare_next = model.TakePrepareNextRequests().size();
    out.prepared_dismissals = model.TakePreparedDismissals().size();
    out.prepared_clear = model.TakePreparedClear();
    out.runtime_cleanup = model.TakeRuntimeCleanupRequest();
    return out;
}

playden::sls::Resolution good_resolution(std::uint32_t app, const char* source) {
    playden::sls::Resolution result;
    result.ok = true;
    result.source_id = source;
    result.metadata.app_id = app;
    result.metadata.depots.push_back({app + 1, 4242, true, 10});
    return result;
}
playden::sls::Resolution failed_resolution() { return {}; }

// The outcome is announced in a modal notice; acknowledge it as a player would.
void acknowledge_notice(Simulation& model) {
    if (has_row(model, "alert-ok")) check(model.action("click-row:alert-ok"), "acknowledge the notice");
}

// Public-catalog re-registration through the Library controls: open the search editor, type,
// confirm, search, deliver an injected result page, then press "Add ... to Lua Den".
void register_from_catalog(Simulation& model, std::uint32_t app, const std::string& title) {
    check(model.action("click-row:library-discover"), "open the Discover search editor");
    check(model.state().editor.active, "search editor is open");
    model.text(title);
    check(model.action("done"), "commit the search text");
    check(model.action("click-row:library-store-search"), "run the public store search");
    const auto query = model.TakeSteamCatalogSearchRequest();
    check(query.has_value() && *query == title, "the store search request is the typed query");
    playden::sls::SteamCatalogPage page;
    page.titles.push_back({app, title});
    page.total = 1;
    model.UpdateSteamCatalogResults(*query, page);
    model.tick();  // the host ticks every frame; that is when the result page reaches the rows
    check(model.action("click-row:" + key("steam-catalog-add-", app)), "press Add to Lua Den on the injected result");
    acknowledge_notice(model);
    check(has_row(model, key("remove-added-", app)), "the new registration offers Remove");
    // The search text stays as the Library filter, which still matches the new registration.
}

void remove_registration(Simulation& model, std::uint32_t app) {
    check(model.action("click-row:" + key("remove-added-", app)), "press Remove on the registration");
    check(has_row(model, "alert-ok"), "the removal outcome is announced");
    acknowledge_notice(model);
}

void discover(Simulation& model, std::uint32_t app) {
    check(model.action("click-row:" + key("added-discover-", app)), "press Check SLS sources");
}

GameSummary owned_game(std::uint32_t app, std::string title) {
    GameSummary summary;
    summary.id = GameId::Steam(app);
    summary.title = std::move(title);
    return summary;
}

// ---------------------------------------------------------------------------------------
// 1. Queued discovery: removing a registration whose check is still waiting in the queue.
void queued_discovery_removal() {
    Sandbox box("queued");
    box.seed({{kA, "Synthetic A"}, {kB, "Synthetic B"}, {kC, "Synthetic C"}});
    auto model = open_library(box);

    discover(model, kA);
    discover(model, kB);
    check(subtitle(model, key("added-discover-", kA)) == "Queued for metadata check", "A shows it is queued");
    remove_registration(model, kA);

    check(!registered_in_ui(model, kA), "removed queued registration leaves the Library");
    check(registered_in_ui(model, kB) && registered_in_ui(model, kC), "other registrations stay");
    check(box.persisted() == std::vector<std::uint32_t>({kB, kC}), "removal is persisted immediately");

    // The queue delivers only B: A's check was withdrawn rather than run for nothing.
    check(model.TakeAddedGameSourceRequest() == std::optional<std::uint32_t>{kB}, "only B's check is delivered");
    model.UpdateAddedGameSourceStatus(kB, "B finished");  // B's check returns; the queue is free again
    check(!model.TakeAddedGameSourceRequest().has_value(), "no check remains for the removed registration");

    // A stray late answer for A (never delivered, e.g. from a previous queue) is inert.
    const auto before = box.registry_bytes();
    model.UpdateAddedGameDiscovery(kA, good_resolution(kA, "stale"));
    model.UpdateAddedGameSourceStatus(kA, "stale status");
    check(!registered_in_ui(model, kA), "a stray answer does not resurrect A");
    check(box.registry_bytes() == before, "a stray answer does not rewrite the registry");
    check(!drain_native_requests(model).any(), "queued-check removal requests nothing native");

    // Registering A again must not inherit the withdrawn check or its "Queued" status.
    register_from_catalog(model, kA, "Synthetic A");
    check(subtitle(model, key("added-discover-", kA)).find("Queued") == std::string::npos,
          "re-registered A does not show the withdrawn queued status");
    check(!model.TakeAddedGameSourceRequest().has_value(), "re-registered A has no inherited check");
    check(box.persisted().size() == 3, "A, B and C are registered again on disk");
    remove_registration(model, kA);
    check(box.persisted() == std::vector<std::uint32_t>({kB, kC}), "second removal is persisted too");

    // Restart: only B and C come back.
    Simulation restarted({}, {}, ModelMode::Live);
    restarted.SetSlsSourcePreferencePath(box.prefs());
    check(restarted.action("click-row:startup-skip") && restarted.action("click-row:home-library"), "restart to library");
    check(!registered_in_ui(restarted, kA), "A stays removed after restart");
    check(registered_in_ui(restarted, kB) && registered_in_ui(restarted, kC), "B and C survive restart");
    check(!restarted.TakeAddedGameSourceRequest().has_value(), "no check is replayed after restart");
    check(!drain_native_requests(restarted).any(), "restart requests nothing native");
}

// ---------------------------------------------------------------------------------------
// 2. Removal while the registration's check is outstanding; the answer arrives afterwards.
void late_success_after_removal() {
    Sandbox box("late-success");
    box.seed({{kA, "Synthetic A"}, {kB, "Synthetic B"}});
    auto model = open_library(box);

    discover(model, kA);
    check(model.TakeAddedGameSourceRequest() == std::optional<std::uint32_t>{kA}, "A's check is outstanding");
    discover(model, kB);  // waits behind the outstanding check
    remove_registration(model, kA);
    check(!registered_in_ui(model, kA), "A leaves the Library while its check is outstanding");
    check(!model.TakeAddedGameSourceRequest().has_value(), "B waits until A's outstanding check returns");

    const auto before = box.registry_bytes();
    model.UpdateAddedGameDiscovery(kA, good_resolution(kA, "late-provider"));
    check(!registered_in_ui(model, kA), "a late success does not resurrect A");
    check(box.registry_bytes() == before, "a late success is not written to the registry");
    check(box.persisted() == std::vector<std::uint32_t>({kB}), "only B remains on disk");
    check(model.TakeAddedGameSourceRequest() == std::optional<std::uint32_t>{kB}, "the queue moves on to B");
    check(!drain_native_requests(model).any(), "late success requests nothing native");

    model.UpdateAddedGameDiscovery(kB, good_resolution(kB, "provider-b"));
    check(subtitle(model, key("added-discover-", kB)).find("SLS: provider-b") != std::string::npos,
          "B still receives its own result");
    check(box.persisted_registry().Find(kB)->source_id == "provider-b", "B's metadata is persisted");

    Simulation restarted({}, {}, ModelMode::Live);
    restarted.SetSlsSourcePreferencePath(box.prefs());
    check(restarted.action("click-row:startup-skip") && restarted.action("click-row:home-library"), "restart to library");
    check(!registered_in_ui(restarted, kA) && registered_in_ui(restarted, kB), "restart keeps only B");
}

void late_failure_after_removal() {
    Sandbox box("late-failure");
    box.seed({{kA, "Synthetic A"}, {kB, "Synthetic B"}});
    auto model = open_library(box);

    // Failure delivered as a status (transport unavailable) after the removal.
    discover(model, kA);
    check(model.TakeAddedGameSourceRequest() == std::optional<std::uint32_t>{kA}, "A's check is outstanding");
    remove_registration(model, kA);
    const auto before = box.registry_bytes();
    model.UpdateAddedGameSourceStatus(kA, "Source discovery transport unavailable");
    check(!registered_in_ui(model, kA), "a late status failure does not resurrect A");
    check(box.registry_bytes() == before, "a late status failure does not rewrite the registry");

    // Failure delivered as an unusable resolution after the removal.
    discover(model, kB);
    check(model.TakeAddedGameSourceRequest() == std::optional<std::uint32_t>{kB}, "B's check is outstanding");
    remove_registration(model, kB);
    model.UpdateAddedGameDiscovery(kB, failed_resolution());
    check(!registered_in_ui(model, kB), "a late failed resolution does not resurrect B");
    check(box.persisted().empty(), "both removals persisted");
    check(!model.TakeAddedGameSourceRequest().has_value(), "no check is left running");
    check(!drain_native_requests(model).any(), "late failures request nothing native");
}

// A failed save of the removal must leave the registration and its outstanding check intact.
void failed_removal_save_keeps_everything() {
    Sandbox box("save-fails");
    box.seed({{kA, "Synthetic A"}, {kB, "Synthetic B"}});
    auto model = open_library(box);
    discover(model, kA);
    check(model.TakeAddedGameSourceRequest() == std::optional<std::uint32_t>{kA}, "A's check is outstanding");

    // A directory squatting on the registry's temp name makes every Save fail on any OS.
    check(fs::create_directory(box.dir / "added-games-v3.tmp"), "block the registry temp file");
    const auto before = box.registry_bytes();
    remove_registration(model, kA);
    check(registered_in_ui(model, kA), "a failed removal keeps the registration listed");
    check(box.registry_bytes() == before && box.persisted() == std::vector<std::uint32_t>({kA, kB}),
          "a failed removal leaves the stored registry untouched");
    check(!drain_native_requests(model).any(), "a failed removal requests nothing native");

    // A queued check for a still-registered game is kept too.
    discover(model, kB);
    remove_registration(model, kB);
    check(registered_in_ui(model, kB), "B stays listed when its removal cannot be saved");

    // The outstanding check was not discarded: once storage works, its answer is applied.
    fs::remove(box.dir / "added-games-v3.tmp");
    model.UpdateAddedGameDiscovery(kA, good_resolution(kA, "after-failure"));
    check(box.persisted_registry().Find(kA) && box.persisted_registry().Find(kA)->source_id == "after-failure",
          "the answer for a still-registered game is applied");
    check(model.TakeAddedGameSourceRequest() == std::optional<std::uint32_t>{kB},
          "B's queued check survived its failed removal");
}

// ---------------------------------------------------------------------------------------
// 3. Re-registering the same identity before the old result returns.
void reregister_before_old_result_returns() {
    for (const bool old_result_is_success : {true, false}) {
        Sandbox box("reregister");
        box.seed({{kA, "Synthetic A"}});
        auto model = open_library(box);

        discover(model, kA);
        check(model.TakeAddedGameSourceRequest() == std::optional<std::uint32_t>{kA}, "A's check is outstanding");
        remove_registration(model, kA);
        register_from_catalog(model, kA, "Synthetic A");
        check(registered_in_ui(model, kA), "A is registered again");
        check(box.persisted() == std::vector<std::uint32_t>({kA}), "the new registration is persisted");
        check(box.persisted_registry().Find(kA)->source_id.empty(), "the new registration starts without metadata");

        // The player asks again for the new registration while the old check is still out.
        discover(model, kA);
        check(!model.TakeAddedGameSourceRequest().has_value(), "the new check waits for the old one to return");

        // The old check now returns. It belongs to the removed registration.
        if (old_result_is_success) model.UpdateAddedGameDiscovery(kA, good_resolution(kA, "old-provider"));
        else model.UpdateAddedGameSourceStatus(kA, "old failure");
        check(box.persisted_registry().Find(kA)->source_id.empty(),
              "the old result is not applied to the new registration");
        check(subtitle(model, key("added-discover-", kA)).find("old-provider") == std::string::npos &&
                  subtitle(model, key("added-discover-", kA)).find("old failure") == std::string::npos,
              "the old result is not shown against the new registration");

        // The new registration's own check then runs and is applied normally.
        check(model.TakeAddedGameSourceRequest() == std::optional<std::uint32_t>{kA}, "the new check is delivered");
        model.UpdateAddedGameDiscovery(kA, good_resolution(kA, "new-provider"));
        check(box.persisted_registry().Find(kA)->source_id == "new-provider", "the new result is applied");
        check(!drain_native_requests(model).any(), "re-registration requests nothing native");
    }
}

// Re-registered, nothing asked again: the old result must still be dropped and the next request
// must not be blocked by it.
void reregister_without_new_check() {
    Sandbox box("reregister-idle");
    box.seed({{kA, "Synthetic A"}});
    auto model = open_library(box);
    discover(model, kA);
    check(model.TakeAddedGameSourceRequest() == std::optional<std::uint32_t>{kA}, "A's check is outstanding");
    remove_registration(model, kA);
    register_from_catalog(model, kA, "Synthetic A");

    model.UpdateAddedGameDiscovery(kA, good_resolution(kA, "old-provider"));
    check(box.persisted_registry().Find(kA)->source_id.empty(), "old success does not leak into the new registration");
    discover(model, kA);
    check(model.TakeAddedGameSourceRequest() == std::optional<std::uint32_t>{kA},
          "the new registration can be checked once the old result has returned");
}

// ---------------------------------------------------------------------------------------
// 4. Native download / install state that exists independently of the registration.
void removal_with_native_state() {
    Sandbox box("native");
    box.seed({{kA, "Synthetic A"}, {kB, "Synthetic B"}, {kC, "Synthetic C"}});
    auto model = open_library(box);

    const auto a = GameId::Steam(kA);
    const auto b = GameId::Steam(kB);
    const auto c = GameId::Steam(kC);
    LiveInstallJob downloading;
    downloading.game_id = a;
    downloading.state = JobState::Downloading;
    downloading.total_bytes = 1000;
    downloading.done_bytes = 400;
    downloading.volume_id = "internal";
    LiveInstallJob queued;
    queued.game_id = c;
    queued.state = JobState::Queued;
    queued.total_bytes = 500;
    queued.volume_id = "internal";
    const std::vector<LiveInstallJob> jobs{downloading, queued};
    const std::vector<LiveInstalledGame> installed{{b, 2000, "internal", true}};
    const std::vector<LiveCompletedDownload> completed{{a, 900, "internal", 1'700'000'000}};
    model.UpdateInstalls(jobs, installed, completed);
    check(subtitle(model, key("added-game-", kA)).find("Downloading") != std::string::npos, "A shows its transfer");
    check(subtitle(model, key("added-game-", kB)).find("Installed files recorded") != std::string::npos,
          "B shows its installation");
    (void)drain_native_requests(model);

    // Removal while a native download exists for the registration.
    remove_registration(model, kA);
    check(!registered_in_ui(model, kA), "A is unregistered");
    check(model.state().jobs.size() == 2, "removal leaves every native job in place");
    const auto still_job = std::find_if(model.state().jobs.begin(), model.state().jobs.end(),
                                        [&](const auto& job) { return job.game_id == a; });
    check(still_job != model.state().jobs.end() && still_job->state == JobState::Downloading,
          "A's download keeps running");
    check(!drain_native_requests(model).any(), "removing a downloading registration cancels nothing");
    // The player's Queue still lists the download, with its Cancel/Pause controls reachable.
    check(model.action("r1") && model.state().navigation.route == Route::Downloads, "R1 opens the Queue");
    check(std::any_of(model.view().rows.begin(), model.view().rows.end(),
                      [&](const auto& row) { return row.kind == playden::homebrew::RowKind::Job && row.game_id == a; }),
          "the Queue still lists A's download after the registration was removed");
    check(model.action("l1") && model.state().navigation.route == Route::Library, "L1 returns to the Library");
    (void)drain_native_requests(model);

    // Removal while a native installation exists.
    remove_registration(model, kB);
    check(!registered_in_ui(model, kB), "B is unregistered");
    check(model.state().installations.size() == 1 && model.state().installations.front().game_id == b,
          "B's installation record is untouched");
    check(!drain_native_requests(model).any(), "removing an installed registration uninstalls nothing");

    // Removal while a job is queued.
    remove_registration(model, kC);
    check(!registered_in_ui(model, kC), "C is unregistered");
    check(!drain_native_requests(model).any(), "removing a queued-transfer registration changes no queue");
    check(model.state().jobs.size() == 2, "all jobs remain after three removals");
    check(box.persisted().empty(), "all three removals are persisted");

    // The installer keeps publishing snapshots for the unregistered titles: no row returns.
    model.UpdateInstalls(jobs, installed, completed);
    check(!registered_in_ui(model, kA) && !registered_in_ui(model, kB) && !registered_in_ui(model, kC),
          "native snapshots do not re-register a game");
    check(box.persisted().empty(), "native snapshots do not write the registry");

    // Restart with the same native state: still unregistered, native state still reported.
    Simulation restarted({}, {}, ModelMode::Live);
    restarted.SetSlsSourcePreferencePath(box.prefs());
    check(restarted.action("click-row:startup-skip") && restarted.action("click-row:home-library"), "restart to library");
    restarted.UpdateInstalls(jobs, installed, completed);
    check(!registered_in_ui(restarted, kA) && !registered_in_ui(restarted, kB) && !registered_in_ui(restarted, kC),
          "removals survive a restart that still has native state");
    check(restarted.state().jobs.size() == 2 && restarted.state().installations.size() == 1,
          "native state is still reported after restart");
    check(!drain_native_requests(restarted).any(), "restart with native state requests nothing");

    // Registering A again re-attaches to the surviving download rather than starting a new one.
    register_from_catalog(restarted, kA, "Synthetic A");
    check(subtitle(restarted, key("added-game-", kA)).find("Downloading") != std::string::npos,
          "re-registered A shows the still-running download");
    check(!drain_native_requests(restarted).any(), "re-registering requests no install");
}

// Removing a registration of a game the player also owns, with that game installed and a
// download queued: the owned game, its installation, and its jobs belong to the account.
void removal_does_not_touch_owned_installed_game() {
    Sandbox box("owned");
    box.seed({{kA, "Synthetic A"}});
    auto model = open_library(box);
    model.UpdateAccount({AuthState::SignedIn, "123", "Synthetic", {}, {}, true});
    check(model.UpdateLibrary({{owned_game(kA, "Synthetic A")}, false, {}, false, true, 100}), "owned library arrives");
    const auto a = GameId::Steam(kA);
    LiveInstallJob update_job;
    update_job.game_id = a;
    update_job.state = JobState::Verifying;
    update_job.total_bytes = 1000;
    update_job.done_bytes = 1000;
    update_job.volume_id = "internal";
    model.UpdateInstalls({update_job}, {{a, 2000, "internal", true}}, {{a, 900, "internal", 1'700'000'000}});
    (void)drain_native_requests(model);

    check(has_row(model, key("remove-added-", kA)), "the registration is removable next to the owned game");
    remove_registration(model, kA);
    check(!has_row(model, key("remove-added-", kA)) && !has_row(model, key("added-discover-", kA)),
          "registration controls are gone");
    check(std::any_of(model.state().games.begin(), model.state().games.end(),
                      [&](const auto& game) { return game.id == a; }),
          "the owned game stays in the library");
    check(std::any_of(model.view().rows.begin(), model.view().rows.end(),
                      [&](const auto& row) { return row.kind == playden::homebrew::RowKind::Game && row.game_id == a; }),
          "the owned game is still listed");
    check(model.state().installations.size() == 1 && model.state().jobs.size() == 1 &&
              model.state().jobs.front().state == JobState::Verifying,
          "owned installation and verification keep their state");
    check(!drain_native_requests(model).any(), "registration removal requests nothing for the owned game");
    check(box.persisted().empty(), "registration removal is persisted");
}

// Cached provider metadata and refresh bookkeeping belong to the registration: after removal
// they must be gone, and registering the same title again starts blank (also after a restart).
void removal_drops_cached_metadata() {
    Sandbox box("metadata");
    {
        AddedGameRegistry registry;
        check(registry.Upsert(kA, "Synthetic A") && registry.Upsert(kB, "Synthetic B"), "seed registrations");
        check(registry.ApplyRefresh(kA, "old-provider", good_resolution(kA, "old-provider").metadata, 1'000), "seed A cache");
        check(registry.ApplyRefresh(kB, "kept-provider", good_resolution(kB, "kept-provider").metadata, 2'000), "seed B cache");
        check(registry.Save(box.dir), "seed registry saved");
    }
    auto model = open_library(box);
    check(subtitle(model, key("added-game-", kA)).find("SLS old-provider") != std::string::npos, "A shows its cache");
    remove_registration(model, kA);
    const auto after_removal = box.persisted_registry();
    check(!after_removal.Find(kA), "A's cached record is gone from disk");
    check(after_removal.Find(kB) && after_removal.Find(kB)->source_id == "kept-provider" &&
              after_removal.Find(kB)->refresh.refreshed_at == 2'000,
          "B's cache and refresh time are untouched");

    register_from_catalog(model, kA, "Synthetic A");
    const AddedGameRegistry reloaded = box.persisted_registry();
    const auto* fresh = reloaded.Find(kA);
    check(fresh != nullptr, "A is registered again");
    check(fresh->source_id.empty() && fresh->metadata.depots.empty() && fresh->refresh.refreshed_at == 0 &&
              fresh->refresh.consecutive_failures == 0,
          "re-registered A has no inherited metadata or refresh state");
    check(subtitle(model, key("added-game-", kA)).find("No cached metadata") != std::string::npos,
          "the Library reports no cached metadata for re-registered A");

    Simulation restarted({}, {}, ModelMode::Live);
    restarted.SetSlsSourcePreferencePath(box.prefs());
    check(restarted.action("click-row:startup-skip") && restarted.action("click-row:home-library"), "restart to library");
    check(subtitle(restarted, key("added-game-", kA)).find("No cached metadata") != std::string::npos,
          "re-registered A still has no cache after restart");
    check(subtitle(restarted, key("added-game-", kB)).find("SLS kept-provider") != std::string::npos,
          "B's cache survives the restart");
}

}  // namespace

int main() {
    queued_discovery_removal();
    late_success_after_removal();
    late_failure_after_removal();
    failed_removal_save_keeps_everything();
    reregister_before_old_result_returns();
    reregister_without_new_check();
    removal_with_native_state();
    removal_does_not_touch_owned_installed_game();
    removal_drops_cached_metadata();
    std::cout << "registration removal regression: passed\n";
    return 0;
}
