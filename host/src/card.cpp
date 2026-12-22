#include "openape/card.hpp"

#include <algorithm>

namespace openape {
namespace {

bool valid_name(std::string_view name) {
    if (name.size() > 255 || name.find_first_of(":\\") != name.npos ||
        name.find('\0') != name.npos) return false;
    for (;;) {
        const auto sep = name.find('/');
        const auto part = name.substr(0, sep);
        if (part.empty() || part == "." || part == "..") return false;
        if (sep == name.npos) return true;
        name.remove_prefix(sep + 1);
    }
}

} // namespace

ReadResult MemoryCard::read(std::string_view name) const {
    if (!valid_name(name)) return {Status::invalid};
    const auto it = files_.find(name);
    if (it == files_.end()) return {Status::not_found};
    return {Status::ok, it->second};
}

bool MemoryCard::matches(std::string_view name, std::span<const std::uint8_t> bytes) const {
    const auto it = files_.find(name);
    return it != files_.end() && std::ranges::equal(it->second, bytes);
}

Status MemoryCard::write(std::string_view name, std::span<const std::uint8_t> bytes) {
    if (!valid_name(name)) return Status::invalid;
    const auto it = files_.find(name);
    const auto space = available_ + (it == files_.end() ? 0 : it->second.size());
    if (bytes.size() > space) return Status::no_space;
    files_.insert_or_assign(std::string(name), std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
    available_ = space - bytes.size();
    return Status::ok;
}

Status MemoryCard::write_files(std::span<const File> files) {
    decltype(files_) staged;
    auto space = available_;
    for (const auto& file : files) {
        if (!valid_name(file.name) || !staged.try_emplace(std::string(file.name)).second)
            return Status::invalid;
        if (const auto it = files_.find(file.name); it != files_.end())
            space += it->second.size();
    }
    for (const auto& file : files) {
        if (file.bytes.size() > space) return Status::no_space;
        space -= file.bytes.size();
        staged.find(file.name)->second.assign(file.bytes.begin(), file.bytes.end());
    }
    // All allocation is complete. Transfer the new nodes without copying
    // any unrelated card payloads.
    for (const auto& [name, bytes] : staged) files_.erase(name);
    files_.merge(staged);
    available_ = space;
    return Status::ok;
}

Status MemoryCard::erase(std::string_view name) {
    if (!valid_name(name)) return Status::invalid;
    const auto it = files_.find(name);
    if (it == files_.end()) return Status::not_found;
    available_ += it->second.size();
    files_.erase(it);
    return Status::ok;
}

} // namespace openape
