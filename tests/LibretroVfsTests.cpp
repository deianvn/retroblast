#include "TestHarness.hpp"
#include "retroblast/host/CoreFileSystem.hpp"
#include "retroblast/host/LibretroHost.hpp"
#include "retroblast/adapters/CoreRegistry.hpp"
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>

namespace {
struct StreamStats { std::size_t reads = 0, seeks = 0; std::vector<std::string> opened; };
class ShortStream final : public kitfs::InputStream {
public:
    ShortStream(std::shared_ptr<std::vector<unsigned char>> bytes, std::shared_ptr<StreamStats> stats)
        : bytes_(std::move(bytes)), stats_(std::move(stats)) {}
    kitfs::Result<std::size_t> read(void* output, std::size_t count) override {
        ++stats_->reads;
        auto n = std::min({count, std::size_t(32749), position_ < bytes_->size() ? bytes_->size() - position_ : 0});
        if (n) std::memcpy(output, bytes_->data() + position_, n);
        position_ += n;
        return n;
    }
    bool canSeek() const noexcept override { return true; }
    kitfs::Result<std::uint64_t> seek(std::uint64_t offset) override { ++stats_->seeks; position_ = offset; return offset; }
    std::uint64_t tell() const noexcept override { return position_; }
    std::optional<std::uint64_t> size() const noexcept override { return bytes_->size(); }
private:
    std::shared_ptr<std::vector<unsigned char>> bytes_;
    std::shared_ptr<StreamStats> stats_;
    std::size_t position_ = 0;
};
class FixtureBackend final : public kitfs::VfsBackend {
public:
    std::map<std::string, std::shared_ptr<std::vector<unsigned char>>> files;
    std::shared_ptr<StreamStats> stats = std::make_shared<StreamStats>();
    std::string name() const override { return "fixture"; }
    kitfs::BackendCapabilities capabilities() const noexcept override { return {}; }
    kitfs::Result<void> connect(const kitfs::Uri&, const std::optional<kitfs::Credentials>&) override { return {}; }
    void disconnect(const std::string&) override {}
    bool isConnected(const std::string&) const override { return true; }
    kitfs::Result<kitfs::Entry> stat(const kitfs::Uri& uri, const std::optional<kitfs::Credentials>&) override {
        kitfs::Entry entry; entry.uri = uri.toString(); entry.name = uri.filename();
        if (const auto it = files.find(uri.path()); it != files.end()) { entry.type = kitfs::EntryType::File; entry.size = it->second->size(); }
        else if (uri.path() == "/share/Disc") entry.type = kitfs::EntryType::Directory;
        else return kitfs::Error::make(kitfs::ErrorCode::NotFound, "Missing fixture");
        return entry;
    }
    kitfs::Result<std::vector<kitfs::Entry>> list(const kitfs::Uri& uri, const std::optional<kitfs::Credentials>& creds) override {
        std::vector<kitfs::Entry> entries;
        for (const auto& [path, bytes] : files) if (uri.child("x").parent().path() == kitfs::Uri::parse("smb://fixture" + path)->parent().path())
            entries.push_back(*stat(*kitfs::Uri::parse("smb://fixture" + path), creds));
        return entries;
    }
    kitfs::Result<std::unique_ptr<kitfs::InputStream>> openRead(const kitfs::Uri& uri, const std::optional<kitfs::Credentials>&) override {
        const auto it = files.find(uri.path());
        if (it == files.end()) return kitfs::Error::make(kitfs::ErrorCode::NotFound, "Missing fixture");
        stats->opened.push_back(uri.path());
        return std::unique_ptr<kitfs::InputStream>(new ShortStream(it->second, stats));
    }
    kitfs::Result<std::unique_ptr<kitfs::OutputStream>> openWrite(const kitfs::Uri&, kitfs::WriteMode, const std::optional<kitfs::Credentials>&) override { return denied(); }
    kitfs::Result<void> mkdir(const kitfs::Uri&, const std::optional<kitfs::Credentials>&) override { return denied(); }
    kitfs::Result<void> remove(const kitfs::Uri&, bool, const std::optional<kitfs::Credentials>&) override { return denied(); }
    kitfs::Result<void> rename(const kitfs::Uri&, const kitfs::Uri&, const std::optional<kitfs::Credentials>&) override { return denied(); }
private:
    static kitfs::Error denied() { return kitfs::Error::make(kitfs::ErrorCode::PermissionDenied, "Read-only fixture"); }
};
void testBufferedVfs() {
    kitfs::FileSystem fs;
    auto backend = std::make_shared<FixtureBackend>();
    auto bytes = std::make_shared<std::vector<unsigned char>>(400003);
    for (std::size_t i = 0; i < bytes->size(); ++i) (*bytes)[i] = static_cast<unsigned char>(i * 13 + 7);
    backend->files["/share/Disc/track 1.bin"] = bytes;
    fs.registerBackend("smb", backend);
    retroblast::host::CoreFileSystem bridge(&fs);
    auto* vfs = bridge.interface();
    const char* path = "smb://fixture/share/Disc/../Disc/track%201.bin";
    auto* file = vfs->open(path, RETRO_VFS_FILE_ACCESS_READ, 0);
    RB_REQUIRE(file && vfs->size(file) == 400003, "Raw SMB URI resolves dot segments and spaces");
    std::vector<unsigned char> sector(2352);
    for (unsigned i = 0; i < 50; ++i) {
        RB_REQUIRE(vfs->read(file, sector.data(), sector.size()) == 2352, "Whole CD sector despite short backend reads");
        RB_REQUIRE(std::equal(sector.begin(), sector.end(), bytes->begin() + i * sector.size()), "Sector data matches");
    }
    RB_REQUIRE(backend->stats->reads == 5 && backend->stats->seeks == 1, "Fifty sector reads share one 128 KiB fill");
    RB_REQUIRE(vfs->seek(file, 100, RETRO_VFS_SEEK_POSITION_START) == 100 && vfs->tell(file) == 100, "Logical seek/tell");
    RB_REQUIRE(vfs->read(file, sector.data(), 16) == 16 && backend->stats->reads == 5, "Backward seek inside read-ahead reuses cache");
    RB_REQUIRE(vfs->seek(file, -5, RETRO_VFS_SEEK_POSITION_END) == 399998, "End-relative seek");
    RB_REQUIRE(vfs->read(file, sector.data(), 10) == 5 && vfs->read(file, sector.data(), 1) == 0, "Partial final read then EOF");
    RB_REQUIRE(vfs->seek(file, INT64_MAX, RETRO_VFS_SEEK_POSITION_CURRENT) == -1, "Overflow rejected");
    RB_REQUIRE(vfs->seek(file, -400004, RETRO_VFS_SEEK_POSITION_END) == -1, "Negative positions rejected");
    RB_REQUIRE(vfs->write(file, sector.data(), 1) == -1 && vfs->truncate(file, 1) == -1, "Network handles stay read-only");
    vfs->close(file);
    RB_REQUIRE(!vfs->open(path, RETRO_VFS_FILE_ACCESS_READ_WRITE, 0), "Network writes cannot open");
    int32_t size = 0;
    RB_REQUIRE(vfs->stat(path, &size) == RETRO_VFS_STAT_IS_VALID && size == 400003, "V3 stat");
    auto* dir = vfs->opendir("smb://fixture/share/Disc", false);
    RB_REQUIRE(dir && vfs->readdir(dir) && std::string(vfs->dirent_get_name(dir)) == "track 1.bin" && !vfs->dirent_is_dir(dir), "V3 directory entries");
    RB_REQUIRE(!vfs->readdir(dir) && vfs->closedir(dir) == 0, "Directory exhaustion and close");
}
// A small original ISO9660 disc with an idle-loop executable. No game or BIOS
// data is copied into these fixtures.
std::vector<unsigned char> originalDisc() {
    std::vector<unsigned char> image(400 * 2048);
    auto little = [](unsigned char* p, uint32_t n) { for (unsigned i=0;i<4;++i) p[i] = n >> (i*8); };
    auto both = [&](unsigned char* p, uint32_t n) { little(p,n); for (unsigned i=0;i<4;++i) p[4+i]=n>>(24-i*8); };
    auto record = [&](unsigned char* p, uint32_t sector, uint32_t size, std::string name, bool directory) {
        const auto length = 33 + name.size() + (name.size()%2 == 0 ? 1 : 0);
        p[0]=length; both(p+2,sector); both(p+10,size); p[18]=126; p[19]=12; p[20]=21;
        p[25]=directory?2:0; p[28]=1; p[31]=1; p[32]=name.size(); std::copy(name.begin(),name.end(),p+33);
        return length;
    };
    auto* volume = image.data()+16*2048;
    volume[0]=1; std::memcpy(volume+1,"CD001",5); volume[6]=1;
    std::memcpy(volume+8,"RETROBLAST",10); std::memcpy(volume+40,"RETROBLAST ORIGINAL",19);
    both(volume+80,400); volume[120]=1; volume[123]=1; volume[124]=1; volume[127]=1;
    volume[129]=8; volume[130]=8;
    record(volume+156,20,2048,std::string(1,'\0'),true);
    auto* terminator=image.data()+17*2048; terminator[0]=255; std::memcpy(terminator+1,"CD001",5); terminator[6]=1;
    auto* directory=image.data()+20*2048;
    std::size_t at=record(directory,20,2048,std::string(1,'\0'),true);
    at+=record(directory+at,20,2048,std::string(1,'\1'),true);
    const std::string boot="BOOT = cdrom:\\RETRO.EXE;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801fff00\r\n";
    at+=record(directory+at,21,boot.size(),"SYSTEM.CNF;1",false);
    record(directory+at,22,4096,"RETRO.EXE;1",false);
    std::copy(boot.begin(),boot.end(),image.begin()+21*2048);
    auto* exe=image.data()+22*2048; std::memcpy(exe,"PS-X EXE",8);
    little(exe+0x10,0x80010000); little(exe+0x18,0x80010000); little(exe+0x1c,2048); little(exe+0x30,0x801fff00);
    little(exe+2048,0x1000ffff);
    return image;
}
std::vector<unsigned char> uncompressedChd(const std::vector<unsigned char>& iso) {
    constexpr unsigned unit=2448, hunk=unit*8;
    const auto frames=iso.size()/2048, hunks=(frames+7)/8;
    const auto metadata=(hunks+1)*hunk;
    const std::string track="TRACK:1 TYPE:MODE2_RAW SUBTYPE:NONE FRAMES:400 PREGAP:0 PGTYPE:MODE2_RAW PGSUB:NONE POSTGAP:0";
    std::vector<unsigned char> chd(metadata+16+track.size()+1);
    auto be = [&](std::size_t at,uint64_t n,unsigned count) { for(unsigned i=0;i<count;++i) chd[at+i]=n>>((count-1-i)*8); };
    std::memcpy(chd.data(),"MComprHD",8); be(8,124,4); be(12,5,4);
    be(32,frames*unit,8); be(40,124,8); be(48,metadata,8); be(56,hunk,4); be(60,unit,4);
    for(std::size_t i=0;i<hunks;++i) be(124+i*4,i+1,4);
    for(std::size_t i=0;i<frames;++i) {
        auto* raw = chd.data()+hunk+i*unit;
        std::fill_n(raw+1,10,0xff);
        const auto msf=i+150;
        auto bcd=[](unsigned n) { return static_cast<unsigned char>(((n/10)<<4)|(n%10)); };
        raw[12]=bcd(msf/(75*60)); raw[13]=bcd(msf/75%60); raw[14]=bcd(msf%75); raw[15]=2; raw[18]=8; raw[22]=8;
        std::copy_n(iso.data()+i*2048,2048,raw+24);
    }
    std::memcpy(chd.data()+metadata,"CHT2",4); be(metadata+4,0x01000000|uint32_t(track.size()+1),4);
    std::copy(track.begin(),track.end(),chd.begin()+metadata+16);
    return chd;
}
void testPs1Streaming() {
#ifdef RETROBLAST_TEST_CORE_DIRECTORY
    kitfs::FileSystem fs;
    auto backend=std::make_shared<FixtureBackend>();
    auto put=[&](std::string path,std::vector<unsigned char> bytes) { backend->files[path]=std::make_shared<std::vector<unsigned char>>(std::move(bytes)); };
    auto text=[&](std::string path,std::string value) { put(path,{value.begin(),value.end()}); };
    const auto iso=originalDisc();
    const auto chd = uncompressedChd(iso);
    std::vector<unsigned char> raw(400 * 2352);
    for (unsigned i=0;i<400;++i) std::copy_n(chd.data()+2448*8+i*2448,2352,raw.data()+i*2352);
    put("/share/Disc/data track.bin",std::move(raw));
    put("/share/Disc/audio.bin",std::vector<unsigned char>(300*2352));
    text("/share/Disc/first.cue","FILE \"data track.bin\" BINARY\n TRACK 01 MODE2/2352\n INDEX 01 00:00:00\nFILE \"audio.bin\" BINARY\n TRACK 02 AUDIO\n INDEX 01 00:00:00\n");
    put("/share/Disc/second.chd",chd);
    text("/share/Disc/set.m3u","# Original test discs\nfirst.cue\nsecond.chd\n");
    fs.registerBackend("smb",backend);
    const auto registry=retroblast::adapters::CoreRegistry::createDefaultPhase0();
    const auto root=std::filesystem::temp_directory_path()/"retroblast_psx_streaming";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root/"bios"); std::filesystem::create_directories(root/"saves");
    for(const auto& core:registry.coresForConsole(retroblast::adapters::ConsoleId::PlayStation)) {
        retroblast::host::LibretroHost host;
        host.setLogCallback([](int, const std::string& message) { std::cerr<<message; });
        retroblast::host::HostConfig cfg;
        cfg.fileSystem=&fs; cfg.systemDirectory=(root/"bios").string(); cfg.saveDirectory=(root/"saves").string();
        std::string error;
        const auto path=std::filesystem::path(RETROBLAST_TEST_CORE_DIRECTORY)/(core.libraryBaseName+RETROBLAST_TEST_CORE_SUFFIX);
        auto binary=retroblast::host::DynamicLibraryCoreBackend::load(path.string(),&error);
        RB_REQUIRE(binary && host.loadCore(std::move(binary),*registry.findAdapter(core.console),core,cfg,&error),"Load "+core.displayName+": "+error);
        for(const auto* name:{"first.cue","second.chd","set.m3u"}) {
            const std::string uri="smb://fixture/share/Disc/"+std::string(name);
            RB_REQUIRE(host.loadRom(uri,{},&error),core.displayName+" streams "+name+": "+error);
            for(int i=0;i<3;++i) RB_REQUIRE(host.stepSingleFrame(),"Run streamed disc");
            if(std::string(name)=="set.m3u") {
                RB_REQUIRE(host.discCount()==2,"Playlist exposes two discs");
                RB_REQUIRE(host.selectDisc(1) && host.currentDisc()==1,"Swap to CHD through disk control");
                RB_REQUIRE(host.stepSingleFrame(),"Run second disc");
                RB_REQUIRE(host.selectDisc(0) && host.currentDisc()==0,"Swap back to multi-file CUE");
            }
            host.unloadRom();
        }
        host.unloadCore();
    }
    for(const auto* name:{"data track.bin","audio.bin","second.chd","set.m3u"})
        RB_REQUIRE(std::find(backend->stats->opened.begin(),backend->stats->opened.end(),"/share/Disc/"+std::string(name))!=backend->stats->opened.end(),"Companion read through VFS: "+std::string(name));
    std::filesystem::remove_all(root);
#endif
}

}
int main() { return retroblast::test::runTestSuite("Buffered libretro VFS", testBufferedVfs) + retroblast::test::runTestSuite("PS1 streaming formats", testPs1Streaming); }
