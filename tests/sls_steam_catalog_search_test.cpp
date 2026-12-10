#include "sls/steam_catalog_search.h"
#include <cassert>
#include <string>
#include <cstdint>
int main() {
  using namespace playden::sls;
  const auto url=SteamStoreSearchUrl("Half Life");
  assert(url.find("term=Half+Life")!=std::string::npos);
  assert(SteamStoreSearchUrl("X").empty());
  assert(SteamStoreSearchUrl("Hello\nworld").empty());
  assert(SteamStoreSearchUrl("Half Life",0,101).empty());
  SteamCatalogPage page;
  assert(ParseSteamStoreSearchResponse(
    R"({"total_count":2,"results_html":"<a data-ds-appid=\"10\"><span class=\"title\">Example &amp; One</span></a><a data-ds-appid=\"20\"><span class=\"title\">Example Two</span></a>"})",
    &page));
  assert(page.total==2 && page.titles.size()==2);
  assert(page.titles[0].app_id==10 && page.titles[0].name=="Example & One");
  assert(page.titles[1].app_id==20 && page.titles[1].name=="Example Two");
  assert(!ParseSteamStoreSearchResponse("not-json",&page));
  assert(page.titles.size()==2);
  assert(ParseSteamStoreSearchResponse(
    R"({"total_count":3,"results_html":"<a data-ds-appid=\"10\"><span class=\"title\">A</span></a><a data-ds-appid=\"10\"><span class=\"title\">Duplicate</span></a>"})",&page));
  assert(page.titles.size()==1);
  // Search results are public catalog entries, not proof of ownership.
  // Validate pagination and URL encoding before any shared UI uses the query.
  const auto paged=SteamStoreSearchUrl("A&B / C",30,25);
  assert(paged.find("term=A%26B+%2F+C")!=std::string::npos);
  assert(paged.find("start=30&count=25")!=std::string::npos);
  assert(SteamStoreSearchUrl("Valid",10001,1).empty());
  assert(SteamStoreSearchUrl("Valid",0,0).empty());
  assert(SteamStoreSearchUrl("Valid",0,100).size()>0);
  assert(SteamStoreSearchUrl(std::string(101,'x')).empty());

  // Malformed and out-of-range app IDs cannot become installable catalog
  // entries. A failed parse must preserve the last successfully loaded page.
  assert(ParseSteamStoreSearchResponse(
    R"({"total_count":999999999,"results_html":"<a data-ds-appid=\"0\"><span class=\"title\">Zero</span></a><a data-ds-appid=\"4294967296\"><span class=\"title\">Overflow</span></a><a data-ds-appid=\"42\"><span class=\"title\">Valid &amp; Safe</span></a>"})",
    &page));
  assert(page.total==1000000 && page.titles.size()==1);
  assert(page.titles[0].app_id==42 && page.titles[0].name=="Valid & Safe");
  assert(!ParseSteamStoreSearchResponse(R"({"total_count":1})",&page));
  assert(page.total==1000000 && page.titles.size()==1);
  assert(!ParseSteamStoreSearchResponse("{}",nullptr));

  // ---- Pagination, offsets and resilience (offline synthetic fixtures only; read-only parsing) ----
  auto row=[](unsigned id,const std::string& name){
    return "<a data-ds-appid=\\\""+std::to_string(id)+"\\\"><span class=\\\"title\\\">"+name+"</span></a>";
  };
  auto body=[](unsigned total,const std::string& html){
    return "{\"total_count\":"+std::to_string(total)+",\"results_html\":\""+html+"\"}";
  };

  // The parsed page carries its offset: next_start advances by the rows returned, has_more by total.
  {
    SteamCatalogPage p;
    assert(ParseSteamStoreSearchPage(body(5,row(1,"One")+row(2,"Two")),0,2,&p));
    assert(p.start==0 && p.next_start==2 && p.total==5 && p.has_more && p.titles.size()==2);
    assert(ParseSteamStoreSearchPage(body(5,row(5,"Five")),4,2,&p));
    assert(p.start==4 && p.next_start==5 && !p.has_more && p.titles.size()==1);
    // The legacy entry point is page 0 with the maximum page size.
    assert(ParseSteamStoreSearchResponse(body(3,row(1,"One")),&p));
    assert(p.start==0 && p.next_start==1 && p.has_more);
  }
  // Invalid start/count never parse (same bounds as SteamStoreSearchUrl) and never touch the output.
  {
    SteamCatalogPage p;
    assert(ParseSteamStoreSearchPage(body(1,row(7,"Seven")),0,1,&p));
    assert(!ParseSteamStoreSearchPage(body(1,row(8,"Eight")),0,0,&p));
    assert(!ParseSteamStoreSearchPage(body(1,row(8,"Eight")),0,101,&p));
    assert(!ParseSteamStoreSearchPage(body(1,row(8,"Eight")),10001,10,&p));
    assert(p.titles.size()==1 && p.titles[0].app_id==7);
  }
  // Rows beyond the requested count are ignored, so a hostile server cannot inflate a page.
  {
    SteamCatalogPage p;
    assert(ParseSteamStoreSearchPage(body(50,row(1,"A")+row(2,"B")+row(3,"C")),10,2,&p));
    assert(p.titles.size()==2 && p.next_start==12 && p.has_more);
  }
  // Empty and malformed responses invent nothing and do not ask for another page.
  {
    SteamCatalogPage p;
    assert(ParseSteamStoreSearchPage(body(500,""),20,10,&p));
    assert(p.titles.empty() && p.total==500 && p.next_start==20 && !p.has_more);
    assert(ParseSteamStoreSearchPage(R"({"results_html":"<div>No results</div>"})",0,10,&p));
    assert(p.titles.empty() && p.total==0 && !p.has_more);
    // Rows that are all malformed (bad id, no title) yield no games and no further pages.
    assert(ParseSteamStoreSearchPage(body(999,
      "<a data-ds-appid=\\\"abc\\\"><span class=\\\"title\\\">Bad</span></a>"
      "<a data-ds-appid=\\\"\\\"><span class=\\\"title\\\">Empty</span></a>"
      "<a data-ds-appid=\\\"-5\\\"><span class=\\\"title\\\">Negative</span></a>"
      "<a data-ds-appid=\\\"77\\\"><span>no title class</span></a>"
      "<a data-ds-appid=\\\"78\\\"><span class=\\\"title\\\"></span></a>"
      "<a data-ds-appid=\\\"79\\\"><span class=\\\"title\\\">   </span></a>"
      "<a data-ds-appid=\\\"80\\\"><span class=\\\"title\\\">Unterminated"),0,30,&p));
    assert(p.titles.empty() && !p.has_more);
    // Truncated JSON, wrong types and non-objects fail without touching the output.
    SteamCatalogPage keep;
    assert(ParseSteamStoreSearchPage(body(2,row(9,"Nine")),0,30,&keep));
    assert(!ParseSteamStoreSearchPage("",0,30,&keep));
    assert(!ParseSteamStoreSearchPage("{",0,30,&keep));
    assert(!ParseSteamStoreSearchPage("[]",0,30,&keep));
    assert(!ParseSteamStoreSearchPage("null",0,30,&keep));
    assert(!ParseSteamStoreSearchPage(R"({"results_html":5})",0,30,&keep));
    assert(!ParseSteamStoreSearchPage(std::string(512*1024+1,' '),0,30,&keep));
    assert(keep.titles.size()==1 && keep.titles[0].app_id==9);
    // A bogus total (negative, string, absent) never makes up a next page.
    assert(ParseSteamStoreSearchPage(R"({"total_count":-4,"results_html":"<a data-ds-appid=\"3\"><span class=\"title\">Three</span></a>"})",0,30,&p));
    assert(p.titles.size()==1 && p.total==0 && !p.has_more);
    assert(ParseSteamStoreSearchPage(R"({"total_count":"many","results_html":"<a data-ds-appid=\"3\"><span class=\"title\">Three</span></a>"})",0,30,&p));
    assert(p.total==0 && !p.has_more);
  }
  // The offset ceiling used by SteamStoreSearchUrl also ends pagination.
  {
    SteamCatalogPage p;
    assert(ParseSteamStoreSearchPage(body(1000000,row(1,"A")+row(2,"B")),9999,2,&p));
    assert(p.next_start==10001 && !p.has_more);
    assert(SteamStoreSearchUrl("Valid",p.next_start,2).empty());
    assert(ParseSteamStoreSearchPage(body(1000000,row(1,"A")+row(2,"B")),9998,2,&p));
    assert(p.next_start==10000 && p.has_more);
    assert(!SteamStoreSearchUrl("Valid",p.next_start,2).empty());
  }
  // Escaped title text: decoded once, never into markup, control characters rejected.
  {
    SteamCatalogPage p;
    assert(ParseSteamStoreSearchPage(body(9,
      row(1,"A &amp; B &quot;C&quot; &#39;D&#39; &#x27;E&#x27; &apos;F&apos;")+
      row(2,"&amp;lt;b&amp;gt; &amp;amp; &lt;i&gt;")+
      row(3,"Caf&#233; &#x1F3AE; Game&trade; &reg; &nbsp;X")+
      row(4,"Unknown &bogus; &#xZZ; &#99999999999; &#0; &amp")+
      row(5,"Tab&#9;Inside")+
      row(6,"  Padded  ")+
      row(7,"Lone &#xD800; surrogate")),0,30,&p));
    assert(p.titles.size()==7);
    assert(p.titles[0].name=="A & B \"C\" 'D' 'E' 'F'");
    assert(p.titles[1].app_id==2 && p.titles[1].name=="&lt;b&gt; &amp; <i>");
    assert(p.titles[2].name=="Caf\xC3\xA9 \xF0\x9F\x8E\xAE Game\xE2\x84\xA2 \xC2\xAE  X");
    assert(p.titles[3].app_id==4 && p.titles[3].name=="Unknown &bogus; &#xZZ; &#99999999999; &#0; &amp");
    // Entities that would decode to control characters or surrogates stay literal text.
    assert(p.titles[4].app_id==5 && p.titles[4].name=="Tab&#9;Inside");
    assert(p.titles[5].app_id==6 && p.titles[5].name=="Padded");
    assert(p.titles[6].app_id==7 && p.titles[6].name=="Lone &#xD800; surrogate");
    // JSON escapes (\u003c, \n) are handled by the JSON layer; a raw newline in a title is rejected.
    assert(ParseSteamStoreSearchPage(R"({"total_count":1,"results_html":"<a data-ds-appid=\"1\"><span class=\"title\">X \u0026 Y</span></a><a data-ds-appid=\"2\"><span class=\"title\">Line\nBreak</span></a>"})",0,30,&p));
    assert(p.titles.size()==1 && p.titles[0].name=="X & Y");
  }
  // Duplicates inside one page and across pages are collapsed; offsets still advance past them.
  {
    SteamCatalogPage p;
    assert(ParseSteamStoreSearchPage(body(6,row(1,"A")+row(1,"A again")+row(2,"B")),0,3,&p));
    assert(p.titles.size()==2 && p.next_start==3 && p.has_more && p.titles[0].name=="A");
    SteamCatalogPage all;
    assert(AppendSteamCatalogPage(&all,p));
    assert(all.titles.size()==2 && all.next_start==3 && all.has_more);
    SteamCatalogPage p2;
    assert(ParseSteamStoreSearchPage(body(6,row(2,"B dup")+row(3,"C")+row(4,"D")),3,3,&p2));
    assert(p2.titles.size()==3 && !p2.has_more);
    assert(AppendSteamCatalogPage(&all,p2));
    assert(all.titles.size()==4 && all.total==6 && all.next_start==6 && !all.has_more);
    assert(all.titles[1].name=="B" && all.titles[2].app_id==3 && all.titles[3].app_id==4);
  }
  // A replayed, skipped or out-of-order page is refused and changes nothing.
  {
    SteamCatalogPage a,b,all;
    assert(ParseSteamStoreSearchPage(body(9,row(1,"A")+row(2,"B")),0,2,&a));
    assert(ParseSteamStoreSearchPage(body(9,row(3,"C")+row(4,"D")),2,2,&b));
    assert(!AppendSteamCatalogPage(&all,b));
    assert(all.titles.empty() && all.next_start==0);
    assert(AppendSteamCatalogPage(&all,a));
    assert(!AppendSteamCatalogPage(&all,a));
    assert(all.titles.size()==2 && all.next_start==2);
    assert(AppendSteamCatalogPage(&all,b));
    assert(all.titles.size()==4 && all.next_start==4);
    assert(!AppendSteamCatalogPage(nullptr,a));
  }
  // A server that keeps returning the same rows (or claims an endless total) cannot loop the client forever.
  {
    SteamCatalogPage all;
    int pages=0;
    while(all.has_more || pages==0){
      SteamCatalogPage next;
      assert(ParseSteamStoreSearchPage(body(1000000,row(1,"Same")+row(2,"Same two")),all.next_start,2,&next));
      assert(AppendSteamCatalogPage(&all,next));
      assert(++pages<=3);
    }
    assert(pages==2 && all.titles.size()==2 && !all.has_more);
  }
  // Even an always-new endless server stops at the offset ceiling.
  {
    SteamCatalogPage all;
    int pages=0;
    unsigned id=1;
    while(all.has_more || pages==0){
      SteamCatalogPage next;
      assert(ParseSteamStoreSearchPage(body(1000000,row(id,"T"+std::to_string(id))+row(id+1,"T"+std::to_string(id+1))),all.next_start,2,&next));
      id+=2;
      assert(AppendSteamCatalogPage(&all,next));
      assert(++pages<=10000);
    }
    assert(pages==5001 && all.next_start==10002 && all.titles.size()==10002);
  }
  // Review follow-up: numeric references for invisible characters must not create blank titles, and C1
  // control references stay literal like C0/DEL references.
  {
    SteamCatalogPage p;
    assert(ParseSteamStoreSearchPage(body(9,
      row(1,"&nbsp;")+
      row(2,"&#160;")+
      row(3,"&#xA0;")+
      row(4,"&#8199;")+
      row(5,"&#x200B;")+
      row(6,"&#xFEFF;&#x3000;")+
      row(7,"&#x202E;")+
      row(8,"&#160;Visible&#x200B;")+
      row(9,"A&#128;B&#x9F;C&#x85;D")+
      row(10,"&#x1F468;&#x200D;&#x1F469;")),0,30,&p));
    // Rows 1-7 are invisible-only and are dropped; rows 8-10 remain, in order.
    assert(p.titles.size()==3);
    assert(p.titles[0].app_id==8 && p.titles[0].name=="Visible");
    assert(p.titles[1].app_id==9 && p.titles[1].name=="A&#128;B&#x9F;C&#x85;D");
    assert(p.titles[2].app_id==10 && p.titles[2].name=="\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9");
    assert(p.next_start==10);
  }
  // Discovery results are catalog entries only: the page type has no ownership, licence or install state.
  static_assert(sizeof(SteamCatalogTitle::app_id)==4,"catalog titles are plain id+name records");

  // Worker integration contract (worker and UI are not modified here).
  // SteamCatalogWorker::Search / Run call SteamStoreSearchUrl(query) (start=0, count=30) and
  // ParseSteamStoreSearchResponse (start=0, count=100). A well-behaved first page therefore
  // matches the explicit count=30 parse; a hostile extra row is accepted only by the legacy wrapper.
  {
    const auto worker_url=SteamStoreSearchUrl("Half Life");
    assert(worker_url.find("start=0&count=30")!=std::string::npos);
    assert(kSteamCatalogDefaultCount==30 && kSteamCatalogMaxCount==100);
    std::string thirty;
    for(unsigned id=1;id<=30;++id)thirty+=row(id,"Title "+std::to_string(id));
    thirty+=row(31,"Extra");
    SteamCatalogPage honoured, requested, legacy;
    const auto first_page=body(90,thirty);
    // Honouring count=30 means the 31st row is absent from the body.
    std::string honoured_html;
    for(unsigned id=1;id<=30;++id)honoured_html+=row(id,"Title "+std::to_string(id));
    assert(ParseSteamStoreSearchPage(body(90,honoured_html),0,kSteamCatalogDefaultCount,&honoured));
    assert(ParseSteamStoreSearchResponse(body(90,honoured_html),&legacy));
    assert(honoured.titles.size()==30 && legacy.titles.size()==30);
    assert(honoured.next_start==30 && legacy.next_start==30 && honoured.has_more && legacy.has_more);
    assert(honoured.titles.back().app_id==30 && legacy.titles.back().name=="Title 30");
    // Same start/count must be used to parse a later page; the legacy wrapper always starts at 0.
    SteamCatalogPage later;
    assert(ParseSteamStoreSearchPage(body(90,row(31,"Next")),30,kSteamCatalogDefaultCount,&later));
    assert(later.start==30 && later.next_start==31 && later.titles.size()==1 && later.has_more);
    assert(ParseSteamStoreSearchResponse(body(90,row(31,"Next")),&legacy));
    assert(legacy.start==0 && legacy.next_start==1);
    assert(!AppendSteamCatalogPage(&honoured,legacy)); // start 0 is not the next offset (30)
    assert(honoured.titles.size()==30 && honoured.next_start==30);
    // If the server ignored count=30 and returned 31 rows, only the legacy (count=100) entry point keeps the extra.
    assert(ParseSteamStoreSearchPage(first_page,0,kSteamCatalogDefaultCount,&requested));
    assert(ParseSteamStoreSearchResponse(first_page,&legacy));
    assert(requested.titles.size()==30 && requested.next_start==30 && requested.has_more);
    assert(legacy.titles.size()==31 && legacy.next_start==31 && legacy.has_more);
    assert(legacy.titles.back().app_id==31 && requested.titles.back().app_id==30);
    // Entity decoding is applied by the parser to the raw body the worker would pass through.
    SteamCatalogPage entities;
    assert(ParseSteamStoreSearchResponse(body(1,row(7,"A &amp;lt;B&amp;gt;")),&entities));
    assert(entities.titles.size()==1 && entities.titles[0].name=="A &lt;B&gt;");
  }
}
