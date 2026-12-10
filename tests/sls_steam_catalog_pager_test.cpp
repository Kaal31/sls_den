#include "sls/steam_catalog_pager.h"
#include <cassert>
#include <cstdio>
#include <string>
using namespace playden::sls;
// Synthetic store-search JSON; no network.
static std::string row(unsigned id){return "<a data-ds-appid=\\\""+std::to_string(id)+"\\\"><span class=\\\"title\\\">T"+std::to_string(id)+"</span></a>";}
static std::string body(unsigned first,unsigned n,unsigned total=1000000){
  std::string h;for(unsigned i=0;i<n;++i)h+=row(first+i);
  return "{\"total_count\":"+std::to_string(total)+",\"results_html\":\""+h+"\"}";
}
int main() {
  {  // bounded paging: offset/count match parser, pages append, caps stop it
    SteamCatalogPager p;
    assert(!p.Begin("x"));
    auto r=p.Begin("Half Life"); assert(r && r->start==0 && r->count==30);
    assert(r->url.find("start=0&count=30")!=std::string::npos);
    assert(!p.RequestMore()); // in flight
    assert(p.Complete(*r,true,body(1,30))==SteamCatalogPageOutcome::Applied);
    unsigned pages=1,next=30;
    while(auto m=p.RequestMore()){
      assert(m->start==next && m->count==30 && m->generation==r->generation);
      assert(m->url.find("start="+std::to_string(next)+"&count=30")!=std::string::npos);
      assert(p.Complete(*m,true,body(next+1,30))==SteamCatalogPageOutcome::Applied);
      next+=30;++pages; assert(pages<=kSteamCatalogMaxPagesPerQuery);
    }
    assert(pages==kSteamCatalogMaxPagesPerQuery && p.pages_loaded()==pages);
    assert(p.accumulated().titles.size()==pages*30 && !p.accumulated().has_more);
    std::printf("bounded paging: stopped after %u pages, %zu titles\n",pages,p.accumulated().titles.size());
  }
  {  // short page ends paging
    SteamCatalogPager p; auto r=p.Begin("Portal");
    assert(p.Complete(*r,true,body(1,10,10))==SteamCatalogPageOutcome::Applied);
    assert(!p.accumulated().has_more && !p.RequestMore());
  }
  {  // stale-result rejection after a changed query
    SteamCatalogPager p; auto a=p.Begin("alpha");
    assert(p.Complete(*a,true,body(1,30))==SteamCatalogPageOutcome::Applied);
    auto more=p.RequestMore(); assert(more);
    auto b=p.Begin("beta"); assert(b && b->generation>more->generation);
    assert(p.accumulated().titles.empty() && p.query()=="beta");
    assert(p.Complete(*more,true,body(31,30))==SteamCatalogPageOutcome::Stale); // late alpha page 2
    assert(p.accumulated().titles.empty());
    assert(p.Complete(*a,true,body(1,30))==SteamCatalogPageOutcome::Stale);     // late alpha page 1
    assert(p.accumulated().titles.empty() && p.in_flight());
    assert(p.Complete(*b,true,body(500,30))==SteamCatalogPageOutcome::Applied);
    assert(p.accumulated().titles.front().app_id==500);
    std::puts("stale-result rejection: late pages of the previous query dropped");
    // same query restarted also invalidates the old request
    auto m=p.RequestMore(); auto again=p.Begin("beta");
    assert(p.Complete(*m,true,body(530,30))==SteamCatalogPageOutcome::Stale);
    // replay of a completed request is stale (not in flight)
    assert(p.Complete(*again,true,body(1,30))==SteamCatalogPageOutcome::Applied);
    assert(p.Complete(*again,true,body(1,30))==SteamCatalogPageOutcome::Stale);
    assert(p.accumulated().titles.size()==30);
  }
  {  // duplicate pages prevented
    SteamCatalogPager p; auto r=p.Begin("dup");
    p.Complete(*r,true,body(1,30));
    auto m=p.RequestMore();
    assert(p.Complete(*m,true,body(1,30))==SteamCatalogPageOutcome::Applied); // all rows already present
    assert(p.accumulated().titles.size()==30 && !p.accumulated().has_more && !p.RequestMore());
  }
  {  // temporary failure preserves prior results; retry same offset; failure cap
    SteamCatalogPager p; auto r=p.Begin("fail");
    p.Complete(*r,true,body(1,30));
    auto m=p.RequestMore();
    assert(p.Complete(*m,false,"")==SteamCatalogPageOutcome::Failed);
    assert(p.accumulated().titles.size()==30 && p.accumulated().next_start==30 && p.accumulated().has_more);
    m=p.RequestMore(); assert(m && m->start==30);
    assert(p.Complete(*m,true,"not-json")==SteamCatalogPageOutcome::Failed);
    m=p.RequestMore(); assert(m && m->start==30);
    assert(p.Complete(*m,true,body(31,30))==SteamCatalogPageOutcome::Applied); // recovery resets counter
    assert(p.consecutive_failures()==0 && p.accumulated().titles.size()==60);
    for(unsigned i=0;i<kSteamCatalogMaxConsecutiveFailures;++i){
      m=p.RequestMore(); assert(m); assert(p.Complete(*m,false,"")==SteamCatalogPageOutcome::Failed);
    }
    assert(!p.RequestMore() && p.accumulated().titles.size()==60);
    assert(p.Begin("fail")); // new search clears the cap
  }
  {  // first-page failure leaves nothing to load
    SteamCatalogPager p; auto r=p.Begin("nothing");
    assert(p.Complete(*r,false,"")==SteamCatalogPageOutcome::Failed && !p.RequestMore());
  }

  {  // skipped-only page: offsets follow rows encountered, but a page with no accepted title stops paging
    // (decision 2026-12-10). Titles made only of invisible characters (&#160;, &#x200B;) are now skipped by PR #2.
    SteamCatalogPager p; auto r=p.Begin("skip");
    assert(p.Complete(*r,true,body(1,30))==SteamCatalogPageOutcome::Applied);
    auto m=p.RequestMore(); assert(m && m->start==30);
    std::string skipped;
    for(unsigned i=0;i<15;++i)skipped+="<a data-ds-appid=\\\""+std::to_string(100+i)+"\\\"><span class=\\\"title\\\">&#160;</span></a>";
    for(unsigned i=0;i<10;++i)skipped+="<a data-ds-appid=\\\""+std::to_string(200+i)+"\\\"><span class=\\\"title\\\">&#x200B;&#x2060;</span></a>";
    for(unsigned i=0;i<5;++i)skipped+=row(1+i); // duplicates of page 1
    assert(p.Complete(*m,true,"{\"total_count\":1000000,\"results_html\":\""+skipped+"\"}")==SteamCatalogPageOutcome::Applied);
    assert(p.accumulated().titles.size()==30);            // nothing added, prior results kept
    assert(p.accumulated().next_start==60);               // advanced by 30 rows encountered, not accepted titles
    assert(!p.accumulated().has_more && !p.RequestMore()); // bounded stop although total_count says more exist
    assert(p.pages_loaded()==2 && p.consecutive_failures()==0);
    std::puts("skipped-only page: offset advanced 30 -> 60 by rows encountered; paging stopped, later results hidden");
    // stale requests still lose to a new query after such a stop
    auto b=p.Begin("fresh");
    assert(p.Complete(*m,true,body(61,30))==SteamCatalogPageOutcome::Stale && p.accumulated().titles.empty());
    assert(p.Complete(*b,true,body(1,30))==SteamCatalogPageOutcome::Applied);
  }
  std::puts("ok");
}
