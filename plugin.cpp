// 自定义命令 — a generic command launcher for the Pulse toolbar.
// Commands are defined by the user on the settings page and registered through
// the frozen pulse.commands V2 table, which (unlike the App helper layer) can
// also update and unregister them while the package stays active.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <pulse/app.hpp>
#include <pulse/kit.hpp>
#include <pulse/commands.h>
#include <pulse/icons.h>
#include "store.h"
#include "runner.h"

#include <algorithm>
#include <cstddef>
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
        // page_handlers_ into the tree's command list. Row actions are indexed by
        // list position so the page can declare them all up front.
        OnSettingsCommand("add", [this] { AddCommand(); });
        for (size_t i = 0; i < cmdstore::kMaxCommands; ++i) {
            OnSettingsCommand("edit." + std::to_string(i), [this, i] { EditAt(i); });
            OnSettingsCommand("run." + std::to_string(i), [this, i] { RunAt(i); });
            OnSettingsCommand("delete." + std::to_string(i), [this, i] { DeleteAt(i); });
        }

        SettingsPage({
            Name(),
            [this] { return SettingsTree(); },
            {{"hint", ""}},
            {},
        });

        Settings().OnReady([this] {
            SyncCommands();
            HookPage();
            page_signature_ = Signature(Desired());
        });
        Settings().OnChanged([this] {
            SyncCommands();
            RefreshPageIfChanged();
        });
        return PULSE_OK;
    }

    void OnLanguageChanged() override {
        group_ = Text(Name());
        applied_.clear();
        SyncCommands();
    }

    void OnStop() override {
        for (auto& live : live_) {
            if (has_commands_ && live.handle) (void)commands_.unregister_command(commands_.context, live.handle);
        }
        live_.clear();
        applied_.clear();
        page_model_ = {};
        page_hooked_ = false;
        page_signature_.clear();
    }

private:
    struct Registered {
        PulseCommandId handle = 0;
        cmdstore::CustomCommand spec;
    };

    // ---- settings page ----------------------------------------------------
    static std::string ProgramName(std::string exe) {
        if (exe.size() >= 2 && exe.front() == '"' && exe.back() == '"') exe = exe.substr(1, exe.size() - 2);
        const size_t slash = exe.find_last_of("\\/");
        if (slash != std::string::npos && slash + 1 < exe.size()) exe.erase(0, slash + 1);
        return exe;
    }

    static std::string Clip(std::string_view text, size_t max_bytes) {
        if (text.size() <= max_bytes) return std::string(text);
        size_t cut = max_bytes > 3 ? max_bytes - 3 : max_bytes;
        while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80) --cut;
        std::string out(text.substr(0, cut));
        if (max_bytes >= 3) out += "…";
        return out;
    }

    static bool ValidUtf8(std::string_view text) {
        if (text.empty()) return true;
        return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                                   static_cast<int>(text.size()), nullptr, 0) > 0;
    }

    std::string RowDetail(const cmdstore::CustomCommand& cmd) const {
        std::string detail = ProgramName(cmd.exe);
        if (!cmd.args.empty()) {
            detail += "  ·  ";
            detail += Clip(cmd.args, 90);
        }
        return detail;
    }

    // The host draws descriptor.detail under the title in the context menu.
    // It rejects control characters and values over 160 bytes.
    std::string MenuDetail(const cmdstore::CustomCommand& cmd) const {
        std::string detail = ProgramName(cmd.exe);
        if (!cmd.args.empty()) {
            detail += ' ';
            detail += cmd.args;
        }
        for (char& c : detail) {
            const auto byte = static_cast<unsigned char>(c);
            if (byte < 32 || byte == 127) c = ' ';
        }
        detail = Clip(detail, 160);
        if (ValidUtf8(detail)) return detail;
        detail = ProgramName(cmd.exe);
        return ValidUtf8(detail) ? detail : std::string();
    }

    ModelNode CommandRow(const cmdstore::CustomCommand& cmd, size_t index) {
        using namespace kit;
        const std::string idx = std::to_string(index);
        auto edit = IconButton("act.edit." + idx, "icon:rename", Text(Tr("编辑", "編輯", "Edit")), "edit." + idx);
        auto run = IconButton("act.run." + idx, "icon:forward", Text(Tr("试运行", "試執行", "Test run")), "run." + idx);
        auto remove = IconButton("act.delete." + idx, "icon:trash", Text(Tr("删除", "刪除", "Delete")), "delete." + idx);
        for (auto* button : {&edit, &run, &remove}) button->MinWidth(34).MaxWidth(34);

        std::vector<ModelNode> actions;
        if (cmd.toolbar) {
            actions.push_back(ModelNode(PULSE_UI_MODEL_TAG, "pin." + idx)
                                  .Text(Text(Tr("已固定", "已固定", "Pinned")))
                                  .Color("accent")
                                  .MinWidth(62).MaxWidth(62));
        }
        actions.push_back(std::move(edit));
        actions.push_back(std::move(run));
        actions.push_back(std::move(remove));

        ModelNode row(PULSE_UI_MODEL_SETTINGS_ROW, "cmd." + idx);
        row.Text(cmd.title).Detail(RowDetail(cmd)).Glyph("icon:" + cmd.icon);
        row.Children(std::move(actions));
        return row;
    }

    ModelTree SettingsTree() {
        using namespace kit;
        auto heading = Heading("commands.title", Text(Tr("命令", "命令", "Commands")));
        heading.Flex(1);

        std::vector<ModelNode> rows;
        const auto list = Desired();
        if (list.empty()) {
            rows.push_back(Empty("list.empty", "icon:lines",
                                 Text(Tr("还没有命令", "還沒有命令", "No commands yet")),
                                 Text(Tr("点「新增」创建第一条。", "點「新增」建立第一筆。", "Press New to create one."))));
        } else {
            for (size_t i = 0; i < list.size(); ++i) {
                if (i) rows.push_back(Divider("cmd.sep." + std::to_string(i)));
                rows.push_back(CommandRow(list[i], i));
            }
        }
        return ModelTree(Page("page", {
            Column("commands", {
                Row("commands.head", {
                    std::move(heading),
                    PrimaryButton("add", Text(Tr("新增", "新增", "New")), "add", "icon:plus"),
                }, 8),
                Card("commands.card", std::move(rows)),
            }, 6),
            Caption("pin.hint",
                Text(Tr("工具栏显示：在右键菜单的「自定义命令」子菜单里，点命令右侧的图钉。",
                        "工具欄顯示：在右鍵選單的「自訂命令」子選單裡，點命令右側的圖釘。",
                        "Toolbar: use the pin icon on the command's row in the Custom commands context submenu."))),
            Live("hint", "hint"),
        }));
    }

    std::vector<cmdstore::CustomCommand> Desired() { return cmdstore::Load(Settings()); }

    void Say(std::string_view message) {
        const std::string value(message);
        if (Settings().Get("hint") != value) (void)Settings().Set("hint", value);
    }

    void HookPage() {
        const uint64_t page = SettingsPageId();
        if (!page) return;
        auto client = SettingsPagesClient::TryQuery(HostApi());
        if (!client) return;
        if (client->QueryModel(page, page_model_) != PULSE_OK) return;
        page_hooked_ = true;
    }

    static int ParseIndex(std::string_view text, int fallback = 0) {
        if (text.empty()) return fallback;
        int value = 0;
        for (const char c : text) {
            if (c < '0' || c > '9') return fallback;
            value = value * 10 + (c - '0');
            if (value > 100000) return fallback;
        }
        return value;
    }

    void RefreshPageIfChanged() {
        const auto sig = Signature(Desired());
        if (sig == page_signature_) return;
        page_signature_ = sig;
        RefreshPage();
    }

    void DeclarePageCommands(ModelTree& tree) {
        tree.Command("add");
        for (size_t i = 0; i < cmdstore::kMaxCommands; ++i) {
            const std::string idx = std::to_string(i);
            tree.Command("edit." + idx).Command("run." + idx).Command("delete." + idx);
        }
    }

    void RefreshPage() {
        if (!page_hooked_ || !page_model_.update) return;
        auto tree = SettingsTree();
        tree.State("hint", Settings().Get("hint", ""));
        DeclarePageCommands(tree);
        const auto built = tree.Build();
        (void)page_model_.update(page_model_.context, SettingsPageId(), &built);
    }

    // ---- edit dialog ------------------------------------------------------
    static std::string Value(const DialogValues& values, const char* key) {
        const auto it = values.find(key);
        return it == values.end() ? std::string() : it->second;
    }

    ModelNode IconPicker() {
        std::vector<ModelNode> buttons;
        buttons.reserve(cmdicons::kNames.size());
        for (const auto name : cmdicons::kNames) {
            const std::string icon_name(name);
            buttons.push_back(kit::IconButton("icon." + icon_name, "icon:" + icon_name, icon_name, "pick." + icon_name));
        }
        ModelNode scroll(PULSE_UI_MODEL_SCROLL_VIEW, "icon.scroll");
        scroll.MinHeight(240).Int(&PulseUiModelNode::max_height, 240);
        scroll.Children({kit::Columns("icon.grid", 8, std::move(buttons), 8)});
        return scroll;
    }

    ModelTree EditorForm(const cmdstore::CustomCommand& cmd) {
        using namespace kit;
        ModelTree tree(Column("form", {
            TextField("title", Text(Tr("标题", "標題", "Title")), "title",
                      Text(Tr("菜单和工具栏按钮上显示的名字", "選單和工具欄按鈕上顯示的名稱", "Name shown in the menu and on the toolbar button"))),
            TextField("exe", Text(Tr("程序", "程式", "Program")), "exe",
                      Text(Tr("要运行的程序，完整路径或 PATH 中的名字", "要執行的程式，完整路徑或 PATH 中的名稱", "Program to run: full path, or a name on PATH"))),
            TextField("args", Text(Tr("参数", "參數", "Arguments")), "args",
                      Text(Tr("传给程序的命令行参数", "傳給程式的命令列參數", "Command-line arguments passed to the program")),
                      Text(Tr("占位符：{dir} 当前目录，{path} 选中项路径，{name} 文件名，{stem} 去扩展名",
                              "佔位符：{dir} 目前目錄，{path} 選取項路徑，{name} 檔名，{stem} 去副檔名",
                              "Placeholders: {dir} folder, {path} selected path, {name} file name, {stem} name without extension"))),
            Section("icon.section", Text(Tr("图标", "圖示", "Icon")), {
                Live("icon.preview", "icon.preview"),
                IconPicker(),
            }),
            SwitchRow("toolbar", Text(Tr("固定到工具栏", "固定到工具欄", "Pin to toolbar")),
                      Text(Tr("每个包最多 2 条会自动固定；工具栏总共 34 个命令位", "每個套件最多 2 條會自動固定；工具欄總共 34 個命令位",
                              "At most 2 per package pin automatically; the toolbar holds 34 command slots")),
                      "toolbar", "icon:star"),
        }, 12));
        tree.State("title", cmd.title)
            .State("exe", cmd.exe)
            .State("args", cmd.args)
            .State("icon", std::to_string(cmdicons::Index(cmd.icon)))
            .State("icon.preview", Format(Text(Tr("当前图标：{0}", "目前圖示：{0}", "Selected icon: {0}")), {cmd.icon}))
            .State("toolbar", cmd.toolbar ? "true" : "false");
        for (const auto name : cmdicons::kNames) tree.Command("pick." + std::string(name));
        return tree;
    }

    void OpenEditor(cmdstore::CustomCommand cmd, bool is_new) {
        auto form = EditorForm(cmd);
        DialogOptions options;
        options.heading = is_new ? Tr("新增命令", "新增命令", "New command") : Tr("编辑命令", "編輯命令", "Edit command");
        options.icon = PULSE_DIALOG_ICON_INFO;
        options.ok = Tr("保存", "儲存", "Save");
        options.cancel = Tr("取消", "取消", "Cancel");
        options.width = 580;
        const PulseStatus shown = Ask(options, &form, [this, cmd = std::move(cmd), is_new](const DialogValues& values) {
            SaveFromDialog(cmd, values, is_new);
        });
        if (shown != PULSE_OK) return;
        for (const auto name : cmdicons::kNames) {
            const std::string icon_name(name);
            (void)Dialog().OnCommand("pick." + icon_name, [this, icon_name](uint64_t, std::string_view) {
                (void)Dialog().SetState("icon", std::to_string(cmdicons::Index(icon_name)));
                (void)Dialog().SetState("icon.preview",
                    Format(Text(Tr("当前图标：{0}", "目前圖示：{0}", "Selected icon: {0}")), {icon_name}));
            });
        }
    }

    void AddCommand() {
        if (Desired().size() >= cmdstore::kMaxCommands) {
            Say(Text(Tr("已达上限 32 条。", "已達上限 32 條。", "Limit of 32 commands reached.")));
            return;
        }
        cmdstore::CustomCommand cmd;
        cmd.title = Text(Tr("新命令", "新命令", "New command"));
        cmd.icon = "refresh";
        OpenEditor(std::move(cmd), true);
    }

    void EditAt(size_t index) {
        const auto list = Desired();
        if (index >= list.size()) return;
        OpenEditor(list[index], false);
    }

    void SaveFromDialog(const cmdstore::CustomCommand& original, const DialogValues& values, bool is_new) {
        cmdstore::CustomCommand cmd = original;
        cmd.title = Value(values, "title");
        cmd.exe = Value(values, "exe");
        cmd.args = Value(values, "args");
        const std::string toolbar = Value(values, "toolbar");
        cmd.toolbar = toolbar == "true" || toolbar == "1";
        const int icon_index = ParseIndex(Value(values, "icon"), cmdicons::Index(cmdicons::kDefault));
        cmd.icon = icon_index >= 0 && icon_index < static_cast<int>(cmdicons::kNames.size())
            ? std::string(cmdicons::kNames[static_cast<size_t>(icon_index)])
            : std::string(cmdicons::kDefault);

        if (cmd.title.empty() || cmd.exe.empty()) {
            Say(Text(Tr("标题和程序都不能为空。", "標題和程式都不能為空。", "Title and program are both required.")));
            return;
        }
        if (cmdstore::HasLineBreak(cmd.title) || cmdstore::HasLineBreak(cmd.exe) || cmdstore::HasLineBreak(cmd.args)) {
            Say(Text(Tr("不能包含换行。", "不能包含換行。", "Line breaks are not allowed.")));
            return;
        }
        if (cmd.title.size() > cmdstore::kMaxTitleBytes || cmd.exe.size() > cmdstore::kMaxExeBytes || cmd.args.size() > cmdstore::kMaxArgsBytes) {
            Say(Text(Tr("内容过长：标题 128 字节、程序 300 字节、参数 560 字节以内。",
                        "內容過長：標題 128 位元組、程式 300 位元組、參數 560 位元組以內。",
                        "Too long: title 128 bytes, program 300 bytes, arguments 560 bytes.")));
            return;
        }
        const std::string encoded = cmdstore::Serialize(cmd);
        if (encoded.size() > cmdstore::kMaxValueBytes) {
            Say(Text(Tr("整条命令超过 1024 字节存储上限。", "整條命令超過 1024 位元組儲存上限。", "This command exceeds the 1024-byte storage cap.")));
            return;
        }

        auto list = Desired();
        if (is_new) {
            if (list.size() >= cmdstore::kMaxCommands) {
                Say(Text(Tr("已达上限 32 条。", "已達上限 32 條。", "Limit of 32 commands reached.")));
                return;
            }
            const long long seq = Settings().GetInt("seq", 0) + 1;
            cmd.id = "c" + std::to_string(seq);
            list.push_back(cmd);
            (void)Settings().Set("seq", std::to_string(seq));
        } else {
            const auto found = std::find_if(list.begin(), list.end(), [&](const auto& c) { return c.id == cmd.id; });
            if (found == list.end()) return;
            *found = cmd;
        }
        (void)Settings().Set(cmdstore::KeyFor(cmd.id), encoded, [this](PulseStatus status, std::string_view error) {
            if (status == PULSE_OK) Say(Text(Tr("已保存。", "已儲存。", "Saved.")));
            else Say(std::string(error));
        });
        (void)Settings().Set("index", cmdstore::JoinIds(list));
    }

    void DeleteAt(size_t index) {
        auto list = Desired();
        if (index >= list.size()) return;
        const cmdstore::CustomCommand removed = list[index];
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(index));
        Confirm(Tr("删除命令", "刪除命令", "Delete command"),
                Format(Text(Tr("确定删除「{0}」吗？", "確定刪除「{0}」嗎？", "Delete \"{0}\"?")), {removed.title}),
                Tr("删除", "刪除", "Delete"),
                [this, list = std::move(list), removed]() {
                    (void)Settings().Remove(cmdstore::KeyFor(removed.id));
                    (void)Settings().Set("index", cmdstore::JoinIds(list));
                    Say(removed.toolbar
                            ? Text(Tr("已删除。工具栏上若已固定，请手动移除。", "已刪除。工具欄上若已固定，請手動移除。",
                                      "Deleted. Unpin it from the toolbar manually if it was pinned."))
                            : Text(Tr("已删除。", "已刪除。", "Deleted.")));
                }, true);
    }

    void RunAt(size_t index) {
        const auto list = Desired();
        if (index >= list.size()) return;
        const auto cmd = list[index];
        const Selection selection = CurrentSelection().value_or(Selection{});
        Launch(cmd.title, cmd.exe, cmdstore::Expand(cmd.args, selection), selection.directory);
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

    PulseCommandDescriptor Describe(const cmdstore::CustomCommand& cmd, std::string& detail) const {
        detail = MenuDetail(cmd);
        PulseCommandDescriptor d{};
        d.size = sizeof(d);
        d.id = View(cmd.id);
        d.title = View(cmd.title);
        d.detail = View(detail);
        d.icon = PULSE_ICON_REFRESH;
        d.icon_name = View(cmd.icon);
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
            std::string detail;
            const auto descriptor = Describe(cmd, detail);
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
    PulseUiModelV1 page_model_{};
    bool page_hooked_ = false;
    std::string page_signature_;
    std::string group_ = "自定义命令";
};

PULSE_APP(CustomCommands)