#include "sls/steam_catalog_search.h"
#include "steam/backend/json.h"
#include <algorithm>
#include <cctype>
#include <limits>
#include <set>
namespace playden::sls {
namespace {
bool digit(unsigned char c) { return c>='0' && c<='9'; }
std::string EscapeUrl(std::string_view s) {
  const char* hex="0123456789ABCDEF";
  std::string out;
  for(unsigned char c:s) {
    if((c>='A'&&c<='Z') || (c>='a'&&c<='z') || digit(c) || c=='-' || c=='_' || c=='.')out.push_back(char(c));
    else if(c==' ')out.push_back('+');
    else {out.push_back('%');out.push_back(hex[c>>4]);out.push_back(hex[c&15]);}
  }
  return out;
}
void AppendUtf8(std::string* out,std::uint32_t cp){
  if(cp<0x80)out->push_back(char(cp));
  else if(cp<0x800){out->push_back(char(0xC0|(cp>>6)));out->push_back(char(0x80|(cp&0x3F)));}
  else if(cp<0x10000){out->push_back(char(0xE0|(cp>>12)));out->push_back(char(0x80|((cp>>6)&0x3F)));out->push_back(char(0x80|(cp&0x3F)));}
  else{out->push_back(char(0xF0|(cp>>18)));out->push_back(char(0x80|((cp>>12)&0x3F)));out->push_back(char(0x80|((cp>>6)&0x3F)));out->push_back(char(0x80|(cp&0x3F)));}
}
bool Decode(std::string_view entity,std::string* out){
  static const struct{const char* name;const char* text;} named[]={
    {"amp","&"},{"quot","\""},{"apos","'"},{"lt","<"},{"gt",">"},{"trade","\xE2\x84\xA2"},{"reg","\xC2\xAE"},{"nbsp"," "}};
  for(const auto& n:named)if(entity==n.name){out->append(n.text);return true;}
  if(entity.size()<2 || entity[0]!='#')return false;
  const bool hexa=entity[1]=='x' || entity[1]=='X';
  const auto digits=entity.substr(hexa?2:1);
  if(digits.empty() || digits.size()>8)return false;
  std::uint32_t cp=0;
  for(unsigned char c:digits){
    std::uint32_t v;
    if(digit(c))v=c-'0';
    else if(hexa && c>='a' && c<='f')v=c-'a'+10;
    else if(hexa && c>='A' && c<='F')v=c-'A'+10;
    else return false;
    cp=cp*(hexa?16:10)+v;
  }
  // Reject C0/DEL and the C1 controls (U+0080..U+009F) as well; they stay literal like other invalid entities.
  if(cp<32 || (cp>=127 && cp<=0x9F) || cp>0x10FFFF || (cp>=0xD800 && cp<=0xDFFF))return false;
  AppendUtf8(out,cp);
  return true;
}
// Single pass, so "&amp;lt;" becomes the text "&lt;" and is never decoded twice. Unknown entities stay literal.
std::string HtmlEntities(std::string_view value) {
  std::string out;
  for(std::size_t i=0;i<value.size();++i){
    if(value[i]=='&'){
      const auto semi=value.find(';',i+1);
      if(semi!=value.npos && semi-i<=12 && Decode(value.substr(i+1,semi-i-1),&out)){i=semi;continue;}
    }
    out.push_back(value[i]);
  }
  return out;
}
// Titles come from JSON strings, which the JSON layer already validates as UTF-8 and rejects for raw
// control bytes, so only ASCII controls inserted some other way need rejecting here.
bool HasControl(std::string_view s){
  for(unsigned char c:s)if(c<32 || c==127)return true;
  return false;
}
// UTF-8 encodings of Unicode White_Space (U+0085, U+00A0, U+1680, U+2000..U+200A, U+2028, U+2029, U+202F,
// U+205F, U+3000) and of default-ignorable format characters (U+200B..U+200F, U+202A..U+202E, U+2060,
// U+2066..U+2069, U+FEFF), including the joiners U+200C/U+200D. Only leading and trailing runs are trimmed.
bool InvisibleAt(std::string_view s,std::size_t i,std::size_t* length){
  static const char* const invisible[]={
    "\xC2\x85","\xC2\xA0","\xE1\x9A\x80",
    "\xE2\x80\x80","\xE2\x80\x81","\xE2\x80\x82","\xE2\x80\x83","\xE2\x80\x84","\xE2\x80\x85",
    "\xE2\x80\x86","\xE2\x80\x87","\xE2\x80\x88","\xE2\x80\x89","\xE2\x80\x8A","\xE2\x80\x8B",
    "\xE2\x80\x8C","\xE2\x80\x8D","\xE2\x80\x8E","\xE2\x80\x8F",
    "\xE2\x80\xA8","\xE2\x80\xA9","\xE2\x80\xAA","\xE2\x80\xAB","\xE2\x80\xAC","\xE2\x80\xAD",
    "\xE2\x80\xAE","\xE2\x80\xAF","\xE2\x81\xA0","\xE2\x81\xA6","\xE2\x81\xA7","\xE2\x81\xA8",
    "\xE2\x81\xA9","\xE3\x80\x80","\xEF\xBB\xBF"};
  const unsigned char c=static_cast<unsigned char>(s[i]);
  if(c==' ' || c=='\t' || c=='\r' || c=='\n'){*length=1;return true;}
  if(c<0x80)return false;
  for(const char* candidate:invisible){
    const std::size_t n=std::char_traits<char>::length(candidate);
    if(s.size()-i>=n && s.compare(i,n,candidate,n)==0){*length=n;return true;}
  }
  return false;
}
// Trims ASCII and Unicode whitespace and invisible format characters from both ends. Returns false for a
// title without any visible character (for example "&#160;" or "&#x200B;", matching the named "&nbsp;")
// and for a title containing a control character.
bool ValidName(std::string* name){
  const std::string_view s=*name;
  if(HasControl(s))return false;
  std::size_t i=0, begin=std::string::npos, end=0;
  while(i<s.size()){
    const std::size_t at=i;
    std::size_t length=1;
    const bool invisible=InvisibleAt(s,i,&length);
    i+=length;
    if(!invisible){if(begin==std::string::npos)begin=at;end=i;}
  }
  if(begin==std::string::npos)return false;
  name->erase(end);
  name->erase(0,begin);
  return true;
}
}
std::string SteamStoreSearchUrl(std::string_view q,std::uint32_t start,std::uint32_t count) {
  if(q.size()<2 || q.size()>100 || count==0 || count>100 || start>10000)return {};
  for(unsigned char c:q)if(c<32 || c==127)return {};
  return "https://store.steampowered.com/search/results/?term="+EscapeUrl(q)+
    "&start="+std::to_string(start)+"&count="+std::to_string(count)+
    "&infinite=1&cc=US&l=english";
}
bool ParseSteamStoreSearchResponse(std::string_view body,SteamCatalogPage* output) {
  return ParseSteamStoreSearchPage(body,0,kSteamCatalogMaxCount,output);
}
bool ParseSteamStoreSearchPage(std::string_view body,std::uint32_t start,std::uint32_t count,SteamCatalogPage* output) {
  if(!output || body.size()>512*1024 || count==0 || count>kSteamCatalogMaxCount || start>kSteamCatalogMaxStart)return false;
  auto root=steam::json::Parse(body);
  if(!root || !root->is_object())return false;
  const auto* html=root->Find("results_html");
  if(!html || !html->is_string())return false;
  SteamCatalogPage page;
  page.start=start;
  page.next_start=start;
  if(const auto* total=root->Find("total_count")){
    const auto n=total->AsUint64();
    if(n)page.total=static_cast<std::uint32_t>(std::min<std::uint64_t>(*n,1000000));
  }
  const std::string_view text=html->text();
  std::set<std::uint32_t> seen;
  std::uint32_t rows=0;
  std::size_t pos=0;
  while(rows<count && pos<text.size()){
    const auto a=text.find("data-ds-appid=\"",pos);
    if(a==text.npos)break;
    const auto begin=a+15;
    const auto end=text.find('"',begin);
    if(end==text.npos)break;
    ++rows;
    std::uint64_t id=0;
    bool valid=end>begin && end-begin<=10;
    for(auto i=begin;valid && i<end;++i){
      if(!digit(static_cast<unsigned char>(text[i])))valid=false;
      else id=id*10+(text[i]-'0');
    }
    pos=end+1;
    if(!valid || id==0 || id>std::numeric_limits<std::uint32_t>::max())continue;
    const auto title_start=text.find("class=\"title\">",end);
    const auto next_id=text.find("data-ds-appid=\"",end);
    if(title_start==text.npos || (next_id!=text.npos && next_id<title_start))continue;
    const auto name_start=title_start+14;
    const auto name_end=text.find('<',name_start);
    if(name_end==text.npos || name_end-name_start>512)continue;
    std::string name=HtmlEntities(text.substr(name_start,name_end-name_start));
    if(!ValidName(&name) || !seen.insert(static_cast<std::uint32_t>(id)).second)continue;
    page.titles.push_back({static_cast<std::uint32_t>(id),std::move(name)});
    pos=name_end+1;
  }
  page.next_start=start+rows;
  page.has_more=!page.titles.empty() && page.next_start<page.total && page.next_start<=kSteamCatalogMaxStart;
  *output=std::move(page);
  return true;
}
bool AppendSteamCatalogPage(SteamCatalogPage* acc,const SteamCatalogPage& next) {
  if(!acc || next.start!=acc->next_start || next.next_start<next.start)return false;
  std::set<std::uint32_t> seen;
  for(const auto& t:acc->titles)seen.insert(t.app_id);
  std::size_t added=0;
  for(const auto& t:next.titles)
    if(t.app_id && !t.name.empty() && seen.insert(t.app_id).second){acc->titles.push_back(t);++added;}
  acc->total=next.total;
  acc->next_start=next.next_start;
  acc->has_more=next.has_more && added>0 && next.next_start>next.start;
  return true;
}
}
