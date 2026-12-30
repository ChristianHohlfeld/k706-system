#include "model_store.h"
#include <atomic>
#include <cstdlib>
#include <thread>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Zeile %d: %s\n", \
    __LINE__, #expr); std::abort(); } } while (false)

static void raw(const std::string& path, const std::string& data) {
    FILE* f = std::fopen(path.c_str(), "wb");
    CHECK(f);
    CHECK(std::fwrite(data.data(), 1, data.size(), f) == data.size());
    CHECK(std::fclose(f) == 0);
}

int main() {
    using k706::saveModelFile;
    using k706::loadModelFile;
    char root[]="/tmp/k706-model-XXXXXX";
    CHECK(::mkdtemp(root));
    const std::string base=root, path=base+"/model", tmp=path+".tmp";
    const std::string a="A", b(512,'B'), bad("a\0b",3);
    std::string out="alt";
    CHECK(!loadModelFile(path,out) && out.empty());
    CHECK(!saveModelFile("",a) && !saveModelFile(path+"/X",a));
    CHECK(!saveModelFile(path+bad,a) && !loadModelFile(path+bad,out));
    CHECK(!saveModelFile(base,a) && !loadModelFile(base,out));
    raw(tmp,"Abbruch");
    CHECK(saveModelFile(path,a) && loadModelFile(path,out) && out==a);
    struct stat st{};
    CHECK(::stat(path.c_str(),&st)==0 && (st.st_mode&0777)==0600);
    CHECK(::access(tmp.c_str(),F_OK)<0 && errno==ENOENT);
    CHECK(saveModelFile(path,b) && loadModelFile(path,out) && out==b);
    CHECK(!saveModelFile(path,"") && !saveModelFile(path,bad) && !saveModelFile(path,b+"X"));
    CHECK(::mkdir(tmp.c_str(),0700)==0);
    CHECK(!saveModelFile(path,a) && loadModelFile(path,out) && out==b);
    CHECK(::rmdir(tmp.c_str())==0);
    // Ein Leser während vieler Ersetzungen sieht nur vollständige Versionen.
    std::atomic<bool> ready{false},done{false};
    std::thread reader([&]{
        std::string text;
        do {
            CHECK(loadModelFile(path,text) && (text==a || text==b));
            ready=true;
        } while (!done);
    });
    while (!ready) std::this_thread::yield();
    for (int i=0;i<32;++i) CHECK(saveModelFile(path,i%2 ? b : a));
    done=true;
    reader.join();
    for (const auto& data : {std::string{},bad,b+"X"}) {
        raw(path,data);
        out="vorher";
        CHECK(!loadModelFile(path,out) && out.empty());
    }
    CHECK(::unlink(path.c_str())==0);
    CHECK(::mkfifo(path.c_str(),0600)==0);
    CHECK(!loadModelFile(path,out) && !saveModelFile(path,a));
    CHECK(::unlink(path.c_str())==0);
    raw(tmp,"unverändert");
    CHECK(::symlink(tmp.c_str(),path.c_str())==0);
    CHECK(!loadModelFile(path,out) && !saveModelFile(path,a));
    CHECK(loadModelFile(tmp,out) && out=="unverändert");
    CHECK(::unlink(path.c_str())==0 && ::unlink(tmp.c_str())==0);
    CHECK(::rmdir(root)==0);
    std::puts("OK model_store: Grenzen, Fehlpfade, atomarer Austausch, paralleler Leser");
}
