#include "store.h"
#include <cstdio>
#include <string>

static int failures = 0;

static void Check(const char* name, const std::string& got, const std::string& want) {
    const bool ok = got == want;
    if (!ok) ++failures;
    std::printf("%s %s\n    got  = %s\n    want = %s\n", ok ? "PASS" : "FAIL", name, got.c_str(), want.c_str());
}

static void CheckBool(const char* name, bool got, bool want) {
    const bool ok = got == want;
    if (!ok) ++failures;
    std::printf("%s %s (got %d want %d)\n", ok ? "PASS" : "FAIL", name, got ? 1 : 0, want ? 1 : 0);
}

int main() {
    using namespace pulse::sdk;

    Selection empty;
    empty.directory = "C:\\work\\project";
    Check("dir only, nothing selected", cmdstore::Expand("update \"{dir}\"", empty),
          "update \"C:\\work\\project\"");

    Selection one;
    one.directory = "C:\\work";
    one.items.push_back({"C:\\work\\report.final.txt", "report.final.txt", false});
    Check("path of first selected", cmdstore::Expand("/command:commit /path:\"{path}\"", one),
          "/command:commit /path:\"C:\\work\\report.final.txt\"");
    Check("name", cmdstore::Expand("echo {name}", one), "echo report.final.txt");
    Check("stem", cmdstore::Expand("echo {stem}", one), "echo report.final");
    Check("path falls back to dir when empty", cmdstore::Expand("{path}", empty), empty.directory);
    Check("repeated tokens", cmdstore::Expand("{dir}|{dir}", empty), empty.directory + "|" + empty.directory);
    Check("unknown token untouched", cmdstore::Expand("{nope}", empty), "{nope}");

    cmdstore::CustomCommand cmd;
    cmd.id = "c7";
    cmd.title = "SVN 更新当前目录";
    cmd.exe = "svn.exe";
    cmd.args = "update \"{dir}\"";
    cmd.toolbar = true;
    cmd.icon = "download";
    const std::string blob = cmdstore::Serialize(cmd);
    cmdstore::CustomCommand back;
    back.id = cmd.id;
    CheckBool("deserialize accepts", cmdstore::Deserialize(blob, back), true);
    Check("round trip title", back.title, cmd.title);
    Check("round trip exe", back.exe, cmd.exe);
    Check("round trip args", back.args, cmd.args);
    CheckBool("round trip toolbar", back.toolbar, true);
    Check("round trip icon", back.icon, cmd.icon);
    CheckBool("value within 1024 cap", blob.size() <= cmdstore::kMaxValueBytes, true);

    cmdstore::CustomCommand legacy;
    CheckBool("legacy four-field value accepted", cmdstore::Deserialize("old\napp.exe\n\n0", legacy), true);
    Check("legacy value defaults icon", legacy.icon, "refresh");
    cmdstore::CustomCommand invalid;
    (void)cmdstore::Deserialize("bad\napp.exe\n\n0\nnot-an-icon", invalid);
    Check("invalid icon falls back", invalid.icon, "refresh");
    CheckBool("builtin icon count", cmdicons::kNames.size() == 68, true);
    CheckBool("builtin icon valid", cmdicons::IsValid("download"), true);
    CheckBool("builtin icon invalid", cmdicons::IsValid("not-an-icon"), false);
    CheckBool("builtin icon index refresh", cmdicons::Index("refresh") == 37, true);
    CheckBool("builtin icon index download", cmdicons::Index("download") == 57, true);

    cmdstore::CustomCommand plain = cmd;
    plain.toolbar = false;
    cmdstore::CustomCommand back2;
    (void)cmdstore::Deserialize(cmdstore::Serialize(plain), back2);
    CheckBool("toolbar false round trip", back2.toolbar, false);

    CheckBool("id accepts c1", cmdstore::ValidId("c1"), true);
    CheckBool("id rejects space", cmdstore::ValidId("c 1"), false);
    CheckBool("id rejects empty", cmdstore::ValidId(""), false);
    CheckBool("id rejects overlong", cmdstore::ValidId(std::string(33, 'a')), false);
    CheckBool("line break detected", cmdstore::HasLineBreak("a\nb"), true);
    CheckBool("no line break", cmdstore::HasLineBreak("update \"{dir}\""), false);

    std::vector<cmdstore::CustomCommand> list;
    list.push_back(cmd);
    plain.id = "c9";
    list.push_back(plain);
    Check("join ids", cmdstore::JoinIds(list), "c7,c9");
    const auto parts = cmdstore::Split("c7,c9", ',');
    CheckBool("split count", parts.size() == 2, true);

    std::printf("\n%s (%d failures)\n", failures == 0 ? "ALL PASS" : "FAILURES", failures);
    return failures == 0 ? 0 : 1;
}