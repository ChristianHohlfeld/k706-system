#pragma once
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace k706 {
// Nur im Hintergrund. Vertrauenswürdiges privates filesDir, ein Schreiber,
// "<path>.tmp" exklusiv reserviert. Version, Prüfsumme und physikalische
// Grenzen prüft der Aufrufer vor Übernahme in den aktiven Zustand.
namespace model_store_detail {
inline bool syncFd(int fd) {
    int r;
    do { r = ::fsync(fd); } while (r < 0 && errno == EINTR);
    return r == 0;
}
inline bool validPath(const std::string& p) {
    return !p.empty() && p.back() != '/' && p.find('\0') == std::string::npos;
}
}  // namespace model_store_detail

// false nach rename kann bedeuten, dass die neue Datei sichtbar ist, die
// Dauerhaftigkeit des Verzeichniseintrags aber noch nicht bestätigt wurde.
inline bool saveModelFile(const std::string& path, const std::string& data) {
    if (!model_store_detail::validPath(path) || data.empty() || data.size() > 512 ||
        data.find('\0') != std::string::npos) return false;
    const auto slash = path.rfind('/');
    const std::string dir = slash == std::string::npos ? "." :
                            slash == 0 ? "/" : path.substr(0, slash);
    const std::string name = slash == std::string::npos ? path : path.substr(slash+1);
    if (name == "." || name == "..") return false;
    const std::string tmp = name + ".tmp";
    const int dfd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (dfd < 0) return false;
    struct stat st{};
    bool ok = ::fstatat(dfd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0
            ? S_ISREG(st.st_mode) : errno == ENOENT;
    // Eine verwaiste temporäre Datei nach einem Prozessabbruch nie fortschreiben.
    if (ok && ::unlinkat(dfd, tmp.c_str(), 0) < 0 && errno != ENOENT) ok = false;
    const int fd = ok ? ::openat(dfd, tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL |
                                 O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
    if (fd < 0) { ::close(dfd); return false; }
    ok = ::fchmod(fd, 0600) == 0;
    for (size_t pos=0; ok && pos<data.size();) {
        const auto n = ::write(fd, data.data()+pos, data.size()-pos);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok=false; break; }
        pos += static_cast<size_t>(n);
    }
    if (ok) ok = model_store_detail::syncFd(fd);
    if (::close(fd) != 0) ok = false;
    if (ok) ok = ::renameat(dfd, tmp.c_str(), dfd, name.c_str()) == 0;
    if (ok) ok = model_store_detail::syncFd(dfd);
    else ::unlinkat(dfd, tmp.c_str(), 0);
    if (::close(dfd) != 0) ok = false;
    return ok;
}

// Bei Fehler bleibt kein vorheriger Inhalt in out. Auch bei einer parallel
// ausgetauschten Datei liest der bereits geöffnete Deskriptor genau eine Version.
inline bool loadModelFile(const std::string& path, std::string& out) {
    const int fd = model_store_detail::validPath(path) ?
        ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK) : -1;
    out.clear();
    if (fd < 0) return false;
    struct stat st{};
    bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
              st.st_size >= 1 && st.st_size <= 512;
    char buf[513];
    size_t pos=0;
    while (ok && pos<sizeof(buf)) {
        const auto n = ::read(fd, buf+pos, sizeof(buf)-pos);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { ok=false; break; }
        if (n == 0) break;
        pos += static_cast<size_t>(n);
    }
    if (::close(fd) != 0) ok = false;
    if (!ok || pos != static_cast<size_t>(st.st_size) ||
        std::char_traits<char>::find(buf, pos, '\0') != nullptr) return false;
    out.assign(buf, pos);
    return true;
}
}  // namespace k706
