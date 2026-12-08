// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// OS-SESSIONRESTORE (new Community OS behaviour): the pointer of the session snapshot. Settings/session.o3pt says which project folder the snapshot
// Settings/session.o3pj holds unsaved changes of, so that the power-on open (boot_recent_project + boot_session_snapshot, app/save_service.h) restores
// the snapshot only for the project it was taken of. The snapshot file itself is the existing native project format (formats/native): no new format
// for it; this pointer is a new small text file, versioned from its first byte like recent.o3rc (app/recent_list.h), text so that a person can read it:
//
//   line 1   "O3SN 1"            the magic and the version (LF, or CR LF, ends a line)
//   line 2   one project folder name, or EMPTY when the snapshot is stale (the project was saved, or another one was opened: nothing is restored)
//
// The file is at most kMaxFileBytes. THE LOADER never fails: a missing file, a file that is empty, binary, longer than that, whose first line is not exactly
// "O3SN <version>" or whose version is not 1, or whose second line is not a valid name or is empty-but-not-quite, gives an EMPTY pointer (nothing is restored;
// the saved project file opens as before). The only thing a damaged file costs is the unsaved changes.
//
// Pure data: no heap, no I/O, no globals. Main loop only.

#include <o3os/hal/save_guard.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace o3os::app {

class SessionPointer {
 public:
  static constexpr unsigned kVersion = 1;
  static constexpr std::size_t kNameBytes = hal::storage::save::kNameMax + 1;  // a name with its NUL
  // "O3SN 1" and one name, each with CR LF
  static constexpr std::size_t kMaxFileBytes = 8 + hal::storage::save::kNameMax + 2;

  void clear() noexcept { name_[0] = '\0'; }
  // The project folder name the snapshot is of; "" when the pointer is empty (stale: nothing is restored).
  const char* name() const noexcept { return name_; }
  bool empty() const noexcept { return name_[0] == '\0'; }
  // Sets the name (a name the save layer would write; anything else clears). False for a name it would not.
  bool set(const char* name) noexcept {
    if (name == nullptr || !hal::storage::save::valid_name(name)) {
      clear();
      return false;
    }
    std::strncpy(name_, name, sizeof name_ - 1u);
    name_[sizeof name_ - 1u] = '\0';
    return true;
  }

  // The pointer from the bytes of a file (see above): replaces what it held. Never reads past `size`.
  void parse(const std::uint8_t* data, std::size_t size) noexcept {
    clear();
    if (data == nullptr || size > kMaxFileBytes) {
      return;
    }
    static constexpr char kMagic[] = "O3SN 1";
    if (size < sizeof kMagic - 1u || std::memcmp(data, kMagic, sizeof kMagic - 1u) != 0) {
      return;
    }
    std::size_t pos = sizeof kMagic - 1u;
    if (pos < size && data[pos] == '\r') {
      ++pos;
    }
    if (pos >= size || data[pos] != '\n') {
      return;
    }
    ++pos;
    const std::size_t begin = pos;
    while (pos < size && data[pos] != '\n') {
      ++pos;
    }
    std::size_t name_end = pos;
    if (name_end > begin && data[name_end - 1u] == '\r') {
      --name_end;  // (CR LF ends the line, as the header says)
    }
    if (name_end == begin) {
      return;  // the cleared pointer: "O3SN 1" and an empty line
    }
    if (!hal::storage::save::detail::valid_name(reinterpret_cast<const char*>(data + begin), name_end - begin)) {
      return;  // a second line that is not exactly one valid name: stale
    }
    if (pos < size) {
      ++pos;  // the LF that ends the line; anything after it is a damaged file
    }
    if (pos != size) {
      return;
    }
    std::memcpy(name_, data + begin, name_end - begin);
    name_[name_end - begin] = '\0';
  }
  // The file for the pointer into `out` (`cap` bytes): its size, 0 when it does not fit (kMaxFileBytes is always enough).
  std::size_t write(std::uint8_t* out, std::size_t cap) const noexcept {
    static constexpr char kMagic[] = "O3SN 1\n";
    const std::size_t name_len = std::strlen(name_);
    const std::size_t total = sizeof kMagic - 1u + name_len + 1u;  // name and LF
    if (out == nullptr || cap < total) {
      return 0u;
    }
    std::memcpy(out, kMagic, sizeof kMagic - 1u);
    std::memcpy(out + sizeof kMagic - 1u, name_, name_len);
    out[total - 1u] = '\n';
    return total;
  }

 private:
  char name_[kNameBytes] = {};
};

}  // namespace o3os::app
