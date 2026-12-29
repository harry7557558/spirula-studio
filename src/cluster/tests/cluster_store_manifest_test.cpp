#include "cluster/store/ManifestPaths.h"
#include "core/HashLedger.h"

#include <chrono>
#include <fstream>
#include <iostream>
#include <limits>

#ifdef _WIN32
#include <algorithm>
#include <winioctl.h>
#endif

namespace fs = std::filesystem;
using namespace spirula::cluster;

namespace {

void require(bool condition, const char* diagnostic) {
    if (!condition) throw std::runtime_error(diagnostic);
}

template<class Operation>
void refused(Operation operation, const char* diagnostic) {
    try { operation(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(diagnostic);
}

struct Scratch {
    fs::path root = spirula::reserve_file_directory(fs::temp_directory_path() / "spirula-cluster-manifest");
    ~Scratch() {
        std::error_code error;
        fs::remove_all(root, error);
    }
};

void write(const fs::path& file, std::string_view bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out << bytes;
    out.close();
    require(static_cast<bool>(out), "could not write fixture");
}

void directory_link(const fs::path& outside, const fs::path& link) {
#ifdef _WIN32
    // A junction tests the reparse-point guard without needing Developer Mode or elevation.
    const auto target = fs::canonical(outside).native();
    const auto substitute = L"\\??\\" + target;
    struct MountPoint {
        DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
        WORD length = 0, reserved = 0;
        WORD substitute_offset = 0, substitute_length = 0, print_offset = 0, print_length = 0;
        wchar_t names[2 * MAX_PATH + 8]{};
    } data;
    require(target.size() + substitute.size() + 2 <= std::size(data.names), "junction fixture path too long");
    data.substitute_length = static_cast<WORD>(substitute.size() * sizeof(wchar_t));
    data.print_offset = static_cast<WORD>(data.substitute_length + sizeof(wchar_t));
    data.print_length = static_cast<WORD>(target.size() * sizeof(wchar_t));
    data.length = static_cast<WORD>(8 + data.print_offset + data.print_length + sizeof(wchar_t));
    std::copy(substitute.begin(), substitute.end(), data.names);
    std::copy(target.begin(), target.end(), data.names + substitute.size() + 1);
    fs::create_directory(link);
    const auto handle = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    require(handle != INVALID_HANDLE_VALUE, "could not open junction fixture");
    DWORD returned = 0;
    const auto ok = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, &data,
        8u + data.length, nullptr, 0, &returned, nullptr);
    CloseHandle(handle);
    require(ok != 0, "could not create junction fixture");
#else
    fs::create_directory_symlink(outside, link);
#endif
}

void portable_manifest(const fs::path& scratch, const fs::path& root) {
    const auto unicode = fs::u8path(u8"images/雪 photo.png");
    write(root / unicode, "abc");
    write(root / "scene/transforms.json", "");
    write(root / "scene/sparse/0/images.bin", "colmap");
    write(root / "run/settings.json", "settings");
    spirula::HashLedger hashes(scratch / "hashes");
    auto manifest = build_manifest(root, hashes);
    require(manifest.size() == 4, "manifest omitted a file or walked outside its root");
    require(fs::exists(scratch / "hashes"), "hashes did not persist outside the dataset");
    const auto& image = manifest.front();
    require(image.path == unicode.generic_u8string() && image.blob.size == 3 &&
        image.blob.sha256 == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
        "UTF-8 image name or SHA-256 is wrong");
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    require(image.mtime_ns > now - 120'000'000'000LL && image.mtime_ns <= now + 2'000'000'000LL,
        "mtime is not expressed in UTC Unix nanoseconds");
    const Blob image_blob = image.blob;
    manifest.front().role = FileRole::View;
    manifest.push_back({"output/maximum", {std::string(64, '7'), std::numeric_limits<std::uint64_t>::max()},
        std::numeric_limits<std::int64_t>::min(), FileRole::Result});
    auto encoded = encode_manifest(manifest);
    const auto decoded = decode_manifest(encoded);
    require(encode_manifest(decoded) == encoded && decoded.back().blob.size == manifest.back().blob.size &&
        decoded.back().mtime_ns == manifest.back().mtime_ns && decoded.back().role == FileRole::Result,
        "manifest did not preserve its full-width values and role");
    encoded.pop_back();
    refused([&] { decode_manifest(encoded); }, "truncated manifest was accepted");
    refused([&] { decode_manifest(encoded + "\tunexpected\n"); }, "unknown manifest column was accepted");

    const auto received = scratch / "attempt";
    fs::create_directory(received);
    const ManifestPaths paths(decoded);
    require(paths.file(u8"images\\雪 photo.png") && paths.is_directory("scene\\sparse") &&
        !paths.file("scene/sparse") && !paths.file("images/missing.png"), "logical Windows lookup is wrong");
    const auto listing = paths.list("scene");
    require(listing.size() == 2 && listing[0].path == "scene/sparse" && listing[0].directory &&
        listing[1].path == "scene/transforms.json" && !listing[1].directory, "direct manifest listing is wrong");
    const auto recursive = paths.list("scene", true);
    require(recursive.size() == 4 && recursive[2].path == "scene/sparse/0/images.bin" &&
        !recursive[2].directory && !fs::exists(received / "scene"), "recursive listing depended on residency");
    refused([&] { paths.list("scene/transforms.json"); }, "listed a file as a directory");

    // These are the strings returned by the existing transforms, COLMAP and settings readers.
    require(paths.resolve_reference(received, "", u8"./images/雪 photo.png") == fs::canonical(received) / unicode &&
        paths.resolve_reference(received, "scene", "sparse\\0\\images.bin") == fs::canonical(received) / "scene/sparse/0/images.bin" &&
        paths.resolve_reference(received, "run", "settings.json") == fs::canonical(received) / "run/settings.json",
        "embedded references did not rebase under the attempt root");
    write(received / "rogue.png", "not in manifest");
    refused([&] { paths.resolve_reference(received, "", "rogue.png"); }, "allowed an unmanifested resident file");
    refused([&] { paths.resolve_reference(received, "scene", "sparse"); }, "allowed a directory as an embedded file");
    refused([&] { paths.resolve_reference(received, "run", "..\\images\\photo.png"); }, "allowed embedded traversal");
    refused([&] { paths.resolve_reference(received, "", "C:\\run\\settings.json"); }, "allowed an absolute embedded setting");
    refused([&] { paths.resolve_reference(received, "", "SCENE/transforms.json"); }, "allowed an undeclared case alias");

    for (std::string path : {"/absolute", "C:drive-relative", "\\\\server\\share", "\\\\?\\C:\\device", "a/../b",
                            "a\\..\\b", "a/.. /b", "a//b", "a/", "a/stream:ads", "a/CON.txt", u8"COM¹.png",
                            "a/trailing.", "a/trailing ", "a/line\nb", "a/\xC0\xAF"}) {
        refused([&] { resolve_path(root, path); }, "unsafe relative filesystem path was accepted");
        refused([&] { validate_manifest({{path, image_blob}}); }, "unsafe wire path was accepted");
    }
    const std::string nul("images/a\0b", 10);
    refused([&] { resolve_path(root, nul); }, "embedded NUL was accepted");
    refused([&] { validate_manifest({{"scene\\transforms.json", image_blob}}); }, "wire path was not canonical");
    refused([&] { validate_manifest({{"a", image_blob}, {"a/b", image_blob}}); }, "file/directory overlap was accepted");
    refused([&] { validate_manifest({{"a/file", image_blob}, {"A/other", image_blob}}); }, "case-alias directories were accepted");
    refused([&] { validate_manifest({{"a", image_blob}, {"A", image_blob}}); }, "case-alias files were accepted");
    refused([&] { validate_manifest({{"a", image_blob}, {"a", image_blob}}); }, "duplicate files were accepted");
    refused([&] { validate_blob({std::string(64, 'A'), 1}); }, "noncanonical digest was accepted");
    require(resolve_path(root, "scene\\sparse/0/images.bin") == fs::canonical(root) / "scene/sparse/0/images.bin",
        "portable filesystem resolution failed");
}

void linked_paths(const fs::path& scratch, const fs::path& root) {
    const auto outside = scratch / "outside";
    const auto link = root / "linked";
    write(outside / "asset", "not under root");
    directory_link(outside, link);
    const Blob blob{std::string(64, '0'), 0};
    const ManifestPaths paths({{"linked/asset", blob}, {"hard", blob}, {"local/asset", blob}});
    spirula::HashLedger hashes(scratch / "hashes");
    refused([&] { resolve_path(root, "linked/asset"); }, "linked parent directory was followed");
    refused([&] { resolve_path(link / ".", "asset"); }, "trailing dot hid a linked task root");
    refused([&] { paths.resolve_reference(root, "linked", "asset"); }, "embedded path followed a linked parent");
    refused([&] { build_manifest(root, hashes); }, "manifest builder followed a directory link");
    fs::remove(link);
    fs::create_hard_link(outside / "asset", root / "hard");
    refused([&] { paths.resolve_reference(root, "", "hard"); }, "embedded path followed a hard link");
    refused([&] { build_manifest(root, hashes); }, "manifest builder accepted a hard link");
    fs::remove(root / "hard");
    fs::create_directories(root / "local/asset");
    refused([&] { paths.resolve_reference(root, "", "local/asset"); }, "declared file was resolved to an on-disk directory");
#ifndef _WIN32
    fs::create_symlink(outside / "missing", root / "hard");
    refused([&] { paths.resolve_reference(root, "", "hard"); }, "dangling symlink was treated as not resident");
#endif
}

}  // namespace

int main() {
    try {
        const Scratch scratch;
        const auto root = scratch.root / "dataset";
        portable_manifest(scratch.root, root);
        linked_paths(scratch.root, root);
        std::cout << "Store manifest, embedded paths, listings and link refusal passed\n";
        return 0;
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return 1;
    }
}
