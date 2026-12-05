#pragma once

#include <cstddef>
#include <string_view>

// Delete guard: whether a path may be deleted (one file, or a directory as a tree). A path is deletable only when it and
// the root it must lie under are both absolute, it lies strictly under the root (never the root itself, never a sibling
// that only shares the root's name as a prefix), and it has no "." or ".." segment. An empty or relative path is never
// deletable, so a delete can never fall back to the process's working folder. '/' and '\' are the same separator;
// letters compare without case (Windows paths). Header-only; no engine types; no heap.

namespace ftcore {

namespace delete_detail {

inline bool isSep(char c) { return c == '/' || c == '\\'; }

inline char fold(char c) {
    if (isSep(c)) return '/';
    if (c >= 'A' && c <= 'Z') return static_cast<char>(c - 'A' + 'a');
    return c;
}

// A drive path ("D:/..." or "D:\...") or a rooted one ("/..." or "\\server\...").
inline bool isAbsolute(std::string_view p) {
    if (p.size() >= 3 && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':' && isSep(p[2]))
        return true;
    return !p.empty() && isSep(p[0]);
}

// Whether any segment is "." or "..".
inline bool hasDotSegment(std::string_view p) {
    std::size_t start = 0;
    for (std::size_t i = 0; i <= p.size(); ++i) {
        if (i == p.size() || isSep(p[i])) {
            const std::string_view seg = p.substr(start, i - start);
            if (seg == "." || seg == "..") return true;
            start = i + 1;
        }
    }
    return false;
}

} // namespace delete_detail

inline bool deletePathAllowed(std::string_view path, std::string_view root) {
    using namespace delete_detail;
    std::size_t rootLen = root.size();
    while (rootLen > 0 && isSep(root[rootLen - 1])) --rootLen;  // "D:/a/" is the root "D:/a"
    // Both absolute; the root still after its trailing separators go, so "/" and "D:/" (a whole drive) are no root.
    if (!isAbsolute(path) || !isAbsolute(root.substr(0, rootLen))) return false;
    if (hasDotSegment(path) || hasDotSegment(root)) return false;
    if (path.size() <= rootLen) return false;
    for (std::size_t i = 0; i < rootLen; ++i)
        if (fold(path[i]) != fold(root[i])) return false;
    if (!isSep(path[rootLen])) return false;  // "D:/ab" is not under "D:/a"
    for (std::size_t i = rootLen + 1; i < path.size(); ++i)
        if (!isSep(path[i])) return true;  // something below the root, not the root with a trailing separator
    return false;
}

// Whether an eye still may be deleted before it is shot again under the same name: deletePathAllowed(path, root), and the
// path names a ".png" file (letters without case) with a name before the extension. The root is the first still's own
// folder (the part before its last separator), so a relative or empty still, a whole drive's top folder, a folder, any other
// kind of file, or a later eye's name that climbs out with ".." is never deleted.
inline bool stillDeleteAllowed(std::string_view path, std::string_view root) {
    using namespace delete_detail;
    if (!deletePathAllowed(path, root)) return false;
    std::size_t nameStart = path.size();
    while (nameStart > 0 && !isSep(path[nameStart - 1])) --nameStart;
    const std::string_view name = path.substr(nameStart);
    constexpr std::string_view kExt = ".png";
    if (name.size() <= kExt.size()) return false;  // "" or ".png" alone: no name
    for (std::size_t i = 0; i < kExt.size(); ++i)
        if (fold(name[name.size() - kExt.size() + i]) != kExt[i]) return false;
    return true;
}

} // namespace ftcore
