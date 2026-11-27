// desktop_entry -- which launcher files register_desktop_entry may rewrite
// (app/gui/DesktopEntry.h): only one that carries the generated key as a key.

#include "app/gui/DesktopEntry.h"

#include <cstdio>
#include <string>

namespace {

int g_failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what.c_str());
    if (!ok) g_failures++;
}

}  // namespace

int main() {
    using gui::desktop_entry_generated;
    const std::string head = "[Desktop Entry]\nType=Application\nName=Spirula Studio\n";
    expect(desktop_entry_generated(head + "X-Spirula-Generated=true\n"), "the entry this program writes is its own");
    expect(desktop_entry_generated(head + "X-Spirula-Generated = true\r\n"), "spaces around the equals sign and CRLF are accepted");
    expect(desktop_entry_generated(head + "X-Spirula-Generated=true"), "a last line without a newline counts");
    expect(!desktop_entry_generated(head), "an entry without the key is someone else's");
    expect(!desktop_entry_generated(head + "# X-Spirula-Generated=true\n"), "the key in a comment is not the key");
    expect(!desktop_entry_generated(head + "#X-Spirula-Generated=true\n"), "nor in a comment without a space");
    expect(!desktop_entry_generated(head + "Comment=was X-Spirula-Generated=true once\n"), "nor inside another key's value");
    expect(!desktop_entry_generated(head + "X-Spirula-Generated=false\n"), "false is not true");
    expect(!desktop_entry_generated(head + "X-Spirula-Generated=true-ish\n"), "a longer value is not true");
    expect(!desktop_entry_generated(head + "NotX-Spirula-Generated=true\n"), "a longer key is another key");
    expect(!desktop_entry_generated(head + "[Desktop Action New]\nX-Spirula-Generated=true\n"),
           "the key in another group does not mark the entry");
    expect(!desktop_entry_generated("X-Spirula-Generated=true\n" + head), "nor before the group starts");
    expect(desktop_entry_generated(head + "[Desktop Action New]\nName=New\n[Desktop Entry]\nX-Spirula-Generated=true\n"),
           "the group may resume after another");
    expect(!desktop_entry_generated(""), "an empty file is not generated");

    std::printf(g_failures ? "FAIL %d\n" : "PASS desktop entry marker\n", g_failures);
    return g_failures ? 1 : 0;
}
