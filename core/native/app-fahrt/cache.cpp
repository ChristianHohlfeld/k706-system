// App cache backend for the unchanged P2 interface. All disk/network work runs on its loader.
#include "../fahrt/p2_daten.h"
#include "../src/messung.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <map>
#include <memory>
#include <mutex>
#include <sys/stat.h>
#include <utime.h>
#include <zlib.h>

namespace p2 { namespace {
std::atomic<bool> needsTrim{true};
constexpr size_t limit=64*1024*1024, tileLimit=8*1024*1024, inflatedLimit=16*1024*1024;
struct File {std::string path;uint64_t size;time_t time;};
void scan(const std::string& path,std::vector<File>& files,int depth=0){
 if(depth>4)return;DIR* dir=opendir(path.c_str());if(!dir)return;
 while(auto* e=readdir(dir)){if(e->d_name[0]=='.')continue;std::string p=path+"/"+e->d_name;struct stat st{};if(lstat(p.c_str(),&st))continue;
 if(S_ISDIR(st.st_mode))scan(p,files,depth+1);else if(S_ISREG(st.st_mode))files.push_back({p,uint64_t(st.st_size),st.st_mtime});}closedir(dir);
}
void trim(const std::string& root,size_t reserve){std::vector<File> f;scan(root+"/omt",f);uint64_t n=0;for(auto& x:f)n+=x.size;
 // 2.22.1: liegengebliebene Zwischendateien (Absturz mitten im Schreiben) nach zwei Minuten entfernen.
 const time_t jetzt=time(nullptr);
 for(auto& x:f)if(x.path.find(".tmp")!=std::string::npos&&x.time+120<jetzt&&!std::remove(x.path.c_str())){n-=x.size;x.size=0;x.path.clear();}
 std::sort(f.begin(),f.end(),[](const File& a,const File& b){return a.time==b.time?a.path<b.path:a.time<b.time;});
 for(auto& x:f){if(n+reserve<=limit)break;if(x.path.empty()||x.path==root+"/omt/vorlage.txt")continue;if(!std::remove(x.path.c_str()))n-=x.size;}
}
// 2.22.1 (M4): Mehrere Kachelcache-Objekte teilen sich einen Ordner (Lader der 3D-Welt, Worker der Karte). Dieselbe Datei
// wird nie zweimal gleichzeitig aus dem Netz geholt: Wer spaeter kommt, wartet auf den laufenden Abruf und liest dessen Datei.
// B6: Kam der laufende Abruf nicht zustande, versucht es der Wartende einmal selbst; eine Ablehnung des Dienstes gilt fuer beide.
// Die Tabellen werden nie abgebaut: Ein Lader kann beim Prozessende noch in einem Abruf stecken.
struct Lauf {bool fertig=false;int erg=-1;};
std::mutex& flugMu=*new std::mutex;std::condition_variable& flugCv=*new std::condition_variable;auto& imFlug=*new std::map<std::string,std::shared_ptr<Lauf>>;
struct Flug {
 std::string p;std::shared_ptr<Lauf> lauf;bool erster;
 explicit Flug(const std::string& pfad):p(pfad){std::unique_lock<std::mutex> l(flugMu);auto& x=imFlug[p];erster=!x;if(erster)x=std::make_shared<Lauf>();lauf=x;if(!erster)flugCv.wait(l,[&]{return lauf->fertig;});}
 ~Flug(){if(erster){{std::lock_guard<std::mutex> l(flugMu);lauf->fertig=true;imFlug.erase(p);}flugCv.notify_all();}}
 int ende(int erg){if(erster){std::lock_guard<std::mutex> l(flugMu);lauf->erg=erg;}return erg;}
 bool abgelehnt()const{return !erster&&lauf->erg==-2;}
};
std::mutex& vorlageMu=*new std::mutex;   // schuetzt Kachelcache::vorlage_: zwei Arbeiter der Welt teilen sich ein Objekt (B6)
// B6: Kacheln, die ein Lader mit Netz nicht bekam, samt diesem Lader. Legt spaeter ein anderer (die Karte) die Datei ab, zaehlt
// nachNr weiter: Die Welt haelt ihre Kachel sonst 30 s lang und im Stand fuer immer fuer fehlend (welt3d.cpp).
std::mutex& vermisstMu=*new std::mutex;auto& vermisst=*new std::map<std::string,const void*>;std::atomic<uint64_t> nachNr{1};
void vermissen(const std::string& p,const void* wer){std::lock_guard<std::mutex> l(vermisstMu);if(vermisst.size()>=512)vermisst.clear();auto e=vermisst.emplace(p,wer);if(!e.second&&e.first->second!=wer)e.first->second=nullptr;/* mehrere */}
void gekommen(const std::string& p,const void* wer){std::lock_guard<std::mutex> l(vermisstMu);auto it=vermisst.find(p);if(it==vermisst.end())return;if(it->second!=wer)++nachNr;vermisst.erase(it);}
std::atomic<unsigned> tmpNr{0};
std::atomic<uint64_t> schreibNr{1};   // waechst mit jeder fertig geschriebenen Datei (draufsicht::cache_stand)
bool allowed(const std::string& s){return s.rfind("https://tiles.openfreemap.org/",0)==0&&s.find_first_of("\r\n\\") == std::string::npos;}
}
bool datei_lesen(const std::string& p,std::vector<uint8_t>& out){FILE* f=std::fopen(p.c_str(),"rb");if(!f)return false;std::fseek(f,0,SEEK_END);long n=std::ftell(f);std::rewind(f);if(n<0||n>long(inflatedLimit)){std::fclose(f);return false;}out.resize(n);bool ok=!n||std::fread(out.data(),1,n,f)==size_t(n);std::fclose(f);return ok;}
bool datei_schreiben(const std::string& p,const std::vector<uint8_t>& d){if(d.size()>inflatedLimit)return false;std::string tmp=p+".tmp"+std::to_string(tmpNr++);/* eindeutig je Schreibvorgang (M4) */FILE* f=std::fopen(tmp.c_str(),"wb");if(!f)return false;bool ok=d.empty()||std::fwrite(d.data(),1,d.size(),f)==d.size();ok=std::fclose(f)==0&&ok;if(ok)ok=std::rename(tmp.c_str(),p.c_str())==0;if(!ok)std::remove(tmp.c_str());else ++schreibNr;return ok;}
void ordner_anlegen(const std::string& p){for(size_t i=1;i<=p.size();i++)if(i==p.size()||p[i]=='/')mkdir(p.substr(0,i).c_str(),0700);}
bool gunzip(const std::vector<uint8_t>& in,std::vector<uint8_t>& out){if(in.size()<2||in[0]!=0x1f||in[1]!=0x8b){out=in;return in.size()<=inflatedLimit;}z_stream s{};if(inflateInit2(&s,16+MAX_WBITS)!=Z_OK)return false;s.next_in=const_cast<Bytef*>(in.data());s.avail_in=in.size();out.clear();uint8_t b[16384];int r=Z_OK;while(r==Z_OK){s.next_out=b;s.avail_out=sizeof b;r=inflate(&s,Z_NO_FLUSH);if((r!=Z_OK&&r!=Z_STREAM_END)||out.size()+sizeof b-s.avail_out>inflatedLimit){inflateEnd(&s);out.clear();return false;}out.insert(out.end(),b,b+sizeof b-s.avail_out);}inflateEnd(&s);return r==Z_STREAM_END;}
void Kachelcache::init(const std::string& root,Netz* net){root_=root;netz_=net;needsTrim=true;{std::lock_guard<std::mutex> l(vorlageMu);vorlage_.clear();}vorlage_versucht_=false;std::lock_guard<std::mutex> l(mu_);stat_={};}
std::string Kachelcache::pfad(int z,int x,int y)const{return root_+"/omt/"+std::to_string(z)+"/"+std::to_string(x)+"/"+std::to_string(y)+".mvt";}
// B6: Bis 2.22.0 galt die Vorlage als fehlend, solange der andere Arbeiter sie noch las oder holte; die Welt blieb dann leer.
// Jetzt wartet der zweite auf den ersten. Kommt die Vorlage nicht, versucht es der naechste Auftrag wieder.
bool Kachelcache::vorlage_holen(){
 const std::string datei=root_+"/omt/vorlage.txt";std::vector<uint8_t> b;
 auto da=[&]{
    {std::lock_guard<std::mutex> l(vorlageMu);if(!vorlage_.empty())return true;}
    if(!datei_lesen(datei,b))return false;
    std::string v(b.begin(),b.end());if(!allowed(v))return false;
    std::lock_guard<std::mutex> l(vorlageMu);if(vorlage_.empty())vorlage_=v;return true;
 };
 for(int versuch=0;versuch<2;++versuch){
    if(da())return true;
    if(!netz_)return false;
    Flug flug(datei);
    if(da())return true;
    if(flug.abgelehnt())return false;
    if(!flug.erster)continue;
    uint64_t bytes=0;const int status=netz_->get(kTileJson,b,bytes);{std::lock_guard<std::mutex> l(mu_);stat_.bytes_netz+=bytes;}
    if(status!=200||b.size()>65536){flug.ende(status<0?-1:-2);return false;}
    flug.ende(-2);   // gilt, bis die Antwort geprueft ist
    std::string j(b.begin(),b.end());size_t t=j.find("\"tiles\"");if(t==std::string::npos)return false;size_t a=j.find('[',t);if(a==std::string::npos)return false;a=j.find('"',a);if(a==std::string::npos)return false;size_t e=j.find('"',a+1);if(e==std::string::npos)return false;std::string v=j.substr(a+1,e-a-1);
    if(!allowed(v)||v.find("{z}")==std::string::npos||v.find("{x}")==std::string::npos||v.find("{y}")==std::string::npos)return false;
    {std::lock_guard<std::mutex> l(vorlageMu);vorlage_=v;}
    ordner_anlegen(root_+"/omt");datei_schreiben(datei,std::vector<uint8_t>(v.begin(),v.end()));flug.ende(1);return true;
 }
 return false;
}
int Kachelcache::lade(int z,int x,int y,std::vector<uint8_t>& mvt){
 if(needsTrim.exchange(false))trim(root_,0);
 if(z<0||z>22||x<0||y<0||x>=(1<<z)||y>=(1<<z))return -2;
 const std::string path=pfad(z,x,y);std::vector<uint8_t> b;
 auto lesen=[&]{if(!datei_lesen(path,b)||b.empty())return false;utime(path.c_str(),nullptr);std::lock_guard<std::mutex> l(mu_);++stat_.aus_cache;stat_.bytes_cache+=b.size();messung::cache_bytes(b.size());mvt=std::move(b);return true;};
 // Nicht bekommen: merken und noch einmal nachsehen – ein anderer Lader kann die Datei inzwischen abgelegt haben.
 auto fehlt=[&](int erg){if(netz_){vermissen(path,this);if(lesen()){gekommen(path,this);return 0;}}std::lock_guard<std::mutex> l(mu_);if(erg==-1)++stat_.fehlend_offline;else ++stat_.fehler;return erg;};
 if(lesen())return 0;
 if(!netz_||!vorlage_holen())return fehlt(-1);
 for(int versuch=0;versuch<2;++versuch){
    Flug flug(path);
    if(lesen())return 0;   // ein anderer Lader hat dieselbe Kachel gerade geholt: seine Datei statt eines zweiten Abrufs
    if(flug.abgelehnt())return fehlt(-2);
    if(!flug.erster)continue;
    std::string url;{std::lock_guard<std::mutex> l(vorlageMu);url=vorlage_;}
    auto replace=[&](const char* k,int v){size_t i=url.find(k);if(i!=std::string::npos)url.replace(i,std::strlen(k),std::to_string(v));};replace("{z}",z);replace("{x}",x);replace("{y}",y);
    uint64_t bytes=0;const int status=netz_->get(url,b,bytes);{std::lock_guard<std::mutex> l(mu_);stat_.bytes_netz+=bytes;}
    if((status!=200&&status!=204)||b.size()>tileLimit)return fehlt(flug.ende(status<0?-1:-2));
    if(!gunzip(b,mvt))return fehlt(flug.ende(-2));
    if(mvt.empty())mvt={0};ordner_anlegen(root_+"/omt/"+std::to_string(z)+"/"+std::to_string(x));trim(root_,mvt.size());
    if(datei_schreiben(path,mvt))gekommen(path,this);
    flug.ende(1);std::lock_guard<std::mutex> l(mu_);++stat_.aus_netz;return 1;
 }
 return fehlt(-1);
}
// 2.22.1: beschaedigte Datei entfernen; der naechste lade() holt die Kachel neu (p2_welt.cpp, kachel_laden).
void Kachelcache::verwerfen(int z,int x,int y){std::remove(pfad(z,x,y).c_str());}
// Bundled map seed packages are intentionally not accepted by the application.
int Kachelcache::saat(const uint8_t*,size_t){return -1;}
}
// 2.22.1: Stand des Zwischenspeichers fuer die Karte (draufsicht.h) – sie sieht nur nach, wenn etwas dazugekommen ist.
namespace draufsicht { uint64_t cache_stand(){return p2::schreibNr.load();} uint64_t nachgekommen(){return p2::nachNr.load();} }
