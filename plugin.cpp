// 自定义命令 — a generic command launcher for the Pulse toolbar.
// Commands are defined by the user on the settings page and registered through
// the frozen pulse.commands V2 table, which (unlike the App helper layer) can
// also update and unregister them while the package stays active.
#include <pulse/app.hpp>
#include <pulse/kit.hpp>
#include <pulse/commands.h>
#include <pulse/icons.h>
#include "store.h"
#include "runner.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace pulse::sdk;

class CustomCommands : public App {
public:
    using App::App;

    LocalText Name() const override { return Tr("自定义命令", "自訂命令", "Custom commands"); }

    PulseStatus OnStart() override {
        group_ = Text(Name());
        PulseCommandsV2 table{};
        if (HostApi().Query(PULSE_COMMANDS_INTERFACE_NAME, PULSE_COMMANDS_VERSION_2, table) == PULSE_OK) {
            commands_ = table;
            has_commands_ = true;
        }

        // Declare button callbacks before the page is built: PageTree() collects
        // page_handlers_ into the tree's command list.
        OnSettingsCommand("add", [this] { AddCommand(); });
        OnSettingsCommand("save", [this] { SaveCommand(); });
        OnSettingsCommand("del", [this] { DeleteCommand(); });
        OnSettingsCommand("prev", [this] { Step(-1); });
        OnSettingsCommand("next", [this] { Step(1); });
        OnSettingsCommand("try", [this] { TryDraft(); });

        SettingsPage({
            Name(),
            [this] { return SettingsTree(); },
            {{"index", ""}, {"seq", "0"}, {"cur", ""}, {"cur.label", ""},
             {"f.title", ""}, {"f.exe", ""}, {"f.args", ""}, {"f.toolbar", "false"}, {"hint", ""}},
            {},
        });

        Settings().OnReady([this] {
            SeedDefaults();
            SyncCommands();
            RefreshEditor();
        });
        Settings().OnChanged([this] {
            SyncCommands();
            RefreshEditor();
        });
        return PULSE_OK;
    }

    void OnLanguageChanged() override {
        group_ = Text(Name());
        applied_.clear();
        editor_id_.clear();
        SyncCommands();
        RefreshEditor();
    }

    void OnStop() override {
        for (auto& live : live_) {
            if (has_commands_ && live.handle) (void)commands_.unregister_command(commands_.context, live.handle);
        }
        live_.clear();
        applied_.clear();
    }

private:
    struct Registered {
        PulseCommandId handle = 0;
        cmdstore::CustomCommand spec;
    };

    // ---- settings page ----------------------------------------------------
    ModelTree SettingsTree() {
        using namespace kit;
        return ModelTree(Page("page", {
            Section("list", Text(Tr("命令", "命令", "Commands")), {
                Live("cur.label", "cur.label"),
                Row("nav", {
                    Button("prev", Text(Tr("上一条", "上一條", "Previous")), "prev", "icon:chevron-left"),
                    Button("next", Text(Tr("下一条", "下一條", "Next")), "next", "icon:chevron-right"),
                    Button("add", Text(Tr("新增", "新增", "New")), "add", "icon:add"),
                    DangerButton("del", Text(Tr("删除", "刪除", "Delete")), "del"),
                }, 8),
            }, Text(Tr("每条命令都会出现在右键菜单；带工具栏标记的会自动固定，其余可在右键菜单点图钉手动固定。",
                       "每條命令都會出現在右鍵選單；帶工具欄標記的會自動固定，其餘可在右鍵選單點圖釘手動固定。",
                       "Every command shows in the context menu. Toolbar-flagged ones pin automatically; pin the rest with the pin icon on their menu row."))),
            Section("edit", Text(Tr("编辑", "編輯", "Edit")), {
                TextField("f.title", Text(Tr("标题", "標題", "Title")), "f.title",
                          Text(Tr("例如：SVN 更新当前目录", "例如：SVN 更新目前目錄", "e.g. SVN update folder"))),
                TextField("f.exe", Text(Tr("程序", "程式", "Program")), "f.exe",
                          Text(Tr("完整路径或 PATH 中的名字，例如 svn.exe", "完整路徑或 PATH 中的名字，例如 svn.exe", "Full path, or a name on PATH such as svn.exe"))),
                TextField("f.args", Text(Tr("参数", "參數", "Arguments")), "f.args",
                          Text(Tr("例如：update \"{dir}\"", "例如：update \"{dir}\"", "e.g. update \"{dir}\"")),
                          Text(Tr("占位符：{dir} 当前目录，{path} 选中项路径，{name} 文件名，{stem} 去扩展名",
                                  "佔位符：{dir} 目前目錄，{path} 選取項路徑，{name} 檔名，{stem} 去副檔名",
                                  "Placeholders: {dir} folder, {path} selected path, {name} file name, {stem} name without extension"))),
                SwitchRow("f.toolbar", Text(Tr("固定到工具栏", "固定到工具欄", "Pin to toolbar")),
                          Text(Tr("每个包最多 2 条会自动固定；工具栏总共 34 个命令位", "每個套件最多 2 條會自動固定；工具欄總共 34 個命令位",
                                  "At most 2 per package pin automatically; the toolbar holds 34 command slots")),
                          "f.toolbar", "icon:pin"),
                Row("actions", {
                    PrimaryButton("save", Text(Tr("保存", "儲存", "Save")), "save", "icon:save"),
                    Button("try", Text(Tr("试运行", "試執行", "Test run")), "try", "icon:play"),
                }, 8),
                Live("hint", "hint"),
            }),
        }));
    }

    std::vector<cmdstore::CustomCommand> Desired() { return cmdstore::Load(Settings()); }

    // One working example on first run, so the toolbar button exists immediately.
    void SeedDefaults() {
        if (Settings().GetBool("seeded", false)) return;
        (void)Settings().SetBool("seeded", true);
        if (!Desired().empty()) return;
        cmdstore::CustomCommand cmd;
        cmd.id = "c1";
        cmd.title = Text(Tr("SVN 更新当前目录", "SVN 更新目前目錄", "SVN update folder"));
        cmd.exe = TortoiseProcPath();
        cmd.args = "/command:update /path:\"{dir}\" /closeonend:1";
        cmd.toolbar = true;
        Put("seq", "1");
        (void)Settings().Set(cmdstore::KeyFor(cmd.id), cmdstore::Serialize(cmd));
        Put("index", cmd.id);
        Put("cur", cmd.id);
    }

    static std::string TortoiseProcPath() {
        const std::string installed = "C:\\Program Files\\TortoiseSVN\\bin\\TortoiseProc.exe";
        const std::wstring wide = cmdrun::Widen(installed);
        const DWORD attrs = GetFileAttributesW(wide.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) return installed;
        return "TortoiseProc.exe";
    }

    std::string CurrentId() { return Settings().Get("cur"); }

    // Settings writes are queued, so the cache lags behind. Writing only on a
    // real difference keeps the change notification from re-triggering itself.
    void Put(const std::string& key, const std::string& value) {
        if (Settings().Get(key) != value) (void)Settings().Set(key, value);
    }

    void Say(std::string_view message) { Put("hint", std::string(message)); }

    // Loads one command into the editor fields.
    void ShowEditor(std::string id) {
        const auto list = Desired();
        if (list.empty()) {
            editor_id_.clear();
            editor_value_.clear();
            Put("cur", "");
            Put("cur.label", Text(Tr("还没有命令，点「新增」开始。", "還沒有命令，點「新增」開始。", "No commands yet. Press New to start.")));
            Put("f.title", "");
            Put("f.exe", "");
            Put("f.args", "");
            Put("f.toolbar", "false");
            return;
        }
        size_t index = 0;
        for (size_t i = 0; i < list.size(); ++i) if (list[i].id == id) { index = i; break; }
        const auto& cmd = list[index];
        editor_id_ = cmd.id;
        editor_value_ = Settings().Get(cmdstore::KeyFor(cmd.id));
        Put("cur", cmd.id);
        Put("cur.label", Format(Text(Tr("第 {0} / {1} 条", "第 {0} / {1} 條", "Command {0} of {1}")),
                                {std::to_string(index + 1), std::to_string(list.size())}) + "  ·  " + cmd.title);
        Put("f.title", cmd.title);
        Put("f.exe", cmd.exe);
        Put("f.args", cmd.args);
        Put("f.toolbar", cmd.toolbar ? "true" : "false");
    }

    // Reloads the editor only when the selection or the stored command changed,
    // never while the user is typing into the draft fields.
    void RefreshEditor() {
        const auto list = Desired();
        const std::string cur = CurrentId();
        std::string id = list.empty() ? std::string() : list.front().id;
        for (const auto& cmd : list) if (cmd.id == cur) { id = cur; break; }
        const std::string value = id.empty() ? std::string() : Settings().Get(cmdstore::KeyFor(id));
        if (id == editor_id_ && value == editor_value_) return;
        ShowEditor(id);
    }

    void Step(int delta) {
        const auto list = Desired();
        if (list.empty()) return;
        const std::string cur = CurrentId();
        size_t index = 0;
        for (size_t i = 0; i < list.size(); ++i) if (list[i].id == cur) index = i;
        const long long next = static_cast<long long>(index) + delta;
        const size_t wrapped = next < 0 ? list.size() - 1 : (next >= static_cast<long long>(list.size()) ? 0 : static_cast<size_t>(next));
        ShowEditor(list[wrapped].id);
    }

    void AddCommand() {
        auto list = Desired();
        if (list.size() >= cmdstore::kMaxCommands) {
            Say(Text(Tr("已达上限 32 条。", "已達上限 32 條。", "Limit of 32 commands reached.")));
            return;
        }
        const long long seq = Settings().GetInt("seq", 0) + 1;
        cmdstore::CustomCommand cmd;
        cmd.id = "c" + std::to_string(seq);
        cmd.title = Text(Tr("新命令", "新命令", "New command"));
        cmd.exe = "";
        cmd.args = "";
        cmd.toolbar = false;
        list.push_back(cmd);
        Put("seq", std::to_string(seq));
        (void)Settings().Set(cmdstore::KeyFor(cmd.id), cmdstore::Serialize(cmd));
        Put("index", cmdstore::JoinIds(list));
        Put("cur", cmd.id);
        ShowEditor(cmd.id);
        Say(Text(Tr("已新增，填好程序和参数后点「保存」。", "已新增，填好程式和參數後點「儲存」。", "Added. Fill in program and arguments, then press Save.")));
    }

    void SaveCommand() {
        auto list = Desired();
        const std::string cur = CurrentId();
        const auto found = std::find_if(list.begin(), list.end(), [&](const auto& c) { return c.id == cur; });
        if (found == list.end()) {
            Say(Text(Tr("先点「新增」创建一条命令。", "先點「新增」建立一條命令。", "Press New to create a command first.")));
            return;
        }
        cmdstore::CustomCommand cmd = *found;
        cmd.title = Settings().Get("f.title");
        cmd.exe = Settings().Get("f.exe");
        cmd.args = Settings().Get("f.args");
        cmd.toolbar = Settings().GetBool("f.toolbar", false);

        if (cmd.title.empty() || cmd.exe.empty()) {
            Say(Text(Tr("标题和程序都不能为空。", "標題和程式都不能為空。", "Title and program are both required.")));
            return;
        }
        if (cmdstore::HasLineBreak(cmd.title) || cmdstore::HasLineBreak(cmd.exe) || cmdstore::HasLineBreak(cmd.args)) {
            Say(Text(Tr("不能包含换行。", "不能包含換行。", "Line breaks are not allowed.")));
            return;
        }
        if (cmd.title.size() > cmdstore::kMaxTitleBytes || cmd.exe.size() > cmdstore::kMaxExeBytes ||
            cmd.args.size() > cmdstore::kMaxArgsBytes) {
            Say(Text(Tr("内容过长：标题 128 字节、程序 300 字节、参数 560 字节以内。",
                        "內容過長：標題 128 位元組、程式 300 位元組、參數 560 位元組以內。",
                        "Too long: title 128 bytes, program 300 bytes, arguments 560 bytes.")));
            return;
        }
        const std::string value = cmdstore::Serialize(cmd);
        if (value.size() > cmdstore::kMaxValueBytes) {
            Say(Text(Tr("整条命令超过 1024 字节存储上限。", "整條命令超過 1024 位元組儲存上限。", "This command exceeds the 1024-byte storage cap.")));
            return;
        }
        (void)Settings().Set(cmdstore::KeyFor(cmd.id), value, [this](PulseStatus status, std::string_view error) {
            if (status == PULSE_OK) Say(Text(Tr("已保存。", "已儲存。", "Saved.")));
            else Say(std::string(error));
        });
        SyncCommands();
    }

    void DeleteCommand() {
        auto list = Desired();
        const std::string cur = CurrentId();
        const auto found = std::find_if(list.begin(), list.end(), [&](const auto& c) { return c.id == cur; });
        if (found == list.end()) return;
        const std::string removed = found->id;
        list.erase(found);
        (void)Settings().Remove(cmdstore::KeyFor(removed));
        Put("index", cmdstore::JoinIds(list));
        Put("cur", list.empty() ? std::string() : list.front().id);
        editor_id_.clear();
        SyncCommands();
        RefreshEditor();
        Say(Text(Tr("已删除。工具栏上若已固定，请手动移除。", "已刪除。工具欄上若已固定，請手動移除。", "Deleted. Unpin it from the toolbar manually if it was pinned.")));
    }

    void TryDraft() {
        cmdstore::CustomCommand cmd;
        cmd.title = Settings().Get("f.title");
        cmd.exe = Settings().Get("f.exe");
        cmd.args = Settings().Get("f.args");
        if (cmd.exe.empty()) {
            Say(Text(Tr("先填程序。", "先填程式。", "Fill in the program first.")));
            return;
        }
        Selection selection = CurrentSelection().value_or(Selection{});
        Launch(cmd.title.empty() ? cmd.exe : cmd.title, cmd.exe, cmdstore::Expand(cmd.args, selection), selection.directory);
    }

    // ---- launching --------------------------------------------------------
    void Launch(const std::string& title, const std::string& exe, const std::string& args, const std::string& workdir) {
        (void)RunTask(LocalText(title, title, title),
            [exe, args, workdir](TaskProgress& progress) -> PulseTaskState {
                progress.Report(-1, workdir);
                const auto result = cmdrun::Run(exe, args, workdir, progress);
                if (result.cancelled) return PULSE_TASK_CANCELLED;
                if (!result.started) { progress.Error(result.error); return PULSE_TASK_FAILED; }
                if (result.exit_code != 0) {
                    progress.Error("exit code " + std::to_string(result.exit_code) + "\n" + result.output);
                    return PULSE_TASK_FAILED;
                }
                return PULSE_TASK_COMPLETED;
            },
            [this, title](PulseTaskState state) {
                if (state == PULSE_TASK_COMPLETED) Toast(title, Tone::Success);
                else if (state == PULSE_TASK_CANCELLED) Toast(title, Tone::Warning);
                else Toast(title, Tone::Error);
            });
    }

    // ---- dynamic command registration -------------------------------------
    static void PULSE_CALL Invoke(void* user, PulseCommandId id, const PulseContextSelectionSnapshot* snapshot) noexcept {
        auto* self = static_cast<CustomCommands*>(user);
        try {
            const auto found = std::find_if(self->live_.begin(), self->live_.end(), [&](const Registered& l) { return l.handle == id; });
            if (found == self->live_.end() || !snapshot) return;
            const Selection selection = Selection::Copy(*snapshot);
            const auto spec = found->spec;
            self->Launch(spec.title, spec.exe, cmdstore::Expand(spec.args, selection), selection.directory);
        } catch (...) {
        }
    }

    PulseCommandDescriptor Describe(const cmdstore::CustomCommand& cmd) const {
        PulseCommandDescriptor d{};
        d.size = sizeof(d);
        d.id = View(cmd.id);
        d.title = View(cmd.title);
        d.icon = PULSE_ICON_REFRESH;
        d.kinds = PULSE_COMMAND_FILES | PULSE_COMMAND_DIRECTORIES | PULSE_COMMAND_BACKGROUND;
        d.min_selection = 0;
        d.max_selection = 4096;
        d.group = View(group_);
        d.flags = PULSE_COMMAND_GROUP_SUBMENU | (cmd.toolbar ? PULSE_COMMAND_TOOLBAR : 0u);
        d.invoke = &CustomCommands::Invoke;
        d.user = const_cast<CustomCommands*>(this);
        return d;
    }

    std::string Signature(const std::vector<cmdstore::CustomCommand>& list) const {
        std::string sig;
        for (const auto& cmd : list) sig += cmd.id + "\x1f" + cmdstore::Serialize(cmd) + "\x1e";
        return sig;
    }

    void SyncCommands() {
        if (!has_commands_) return;
        const auto list = Desired();
        const std::string sig = Signature(list);
        if (sig == applied_) return;
        applied_ = sig;

        for (auto it = live_.begin(); it != live_.end();) {
            const auto still = std::find_if(list.begin(), list.end(), [&](const auto& c) { return c.id == it->spec.id; });
            if (still == list.end()) {
                (void)commands_.unregister_command(commands_.context, it->handle);
                it = live_.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& cmd : list) {
            const auto existing = std::find_if(live_.begin(), live_.end(), [&](const Registered& l) { return l.spec.id == cmd.id; });
            const auto descriptor = Describe(cmd);
            if (existing != live_.end()) {
                if (commands_.update_command(commands_.context, existing->handle, &descriptor) == PULSE_OK) existing->spec = cmd;
                continue;
            }
            Registered entry;
            entry.spec = cmd;
            if (commands_.register_command(commands_.context, &descriptor, &entry.handle) == PULSE_OK && entry.handle) {
                live_.push_back(std::move(entry));
            }
        }
    }

    PulseCommandsV2 commands_{};
    bool has_commands_ = false;
    std::vector<Registered> live_;
    std::string applied_;
    std::string editor_id_;
    std::string editor_value_;
    std::string group_ = "自定义命令";
};

PULSE_APP(CustomCommands)