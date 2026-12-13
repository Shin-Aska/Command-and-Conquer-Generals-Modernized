// SPDX-License-Identifier: GPL-3.0-or-later
#include "PreRTS.h"
#include "Common/GameEngine.h"
#include "Common/ModManager.h"
#include "GameClient/GadgetCheckBox.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/UIStyle.h"
#include "GameLogic/GameLogic.h"
#include "Lib/WideCharFns.h"
#include <future>
#include <mutex>
#if defined(ZH_RENDERER_SDL_GPU) || !defined(_WIN32)
#include <SDL3/SDL.h>
#else
#include <shobjidl.h>
#endif

namespace {
GameWindow *list = nullptr, *status = nullptr, *priority = nullptr;
GameWindow *importFile = nullptr, *importFolder = nullptr, *removeButton = nullptr;
GameWindow *erase = nullptr, *cancel = nullptr, *update = nullptr;
bool confirming = false, filling = false;
std::vector<Mods::Mod> rows;
std::string selection, saved;
Mods::Progress progress;
std::future<Mods::Mod> pending;

// The picker may finish on another thread, even after the layout has closed.
// Never capture a GameWindow or call the engine from that callback.
struct Choice {
    std::mutex mutex;
    Mods::fs::path path;
    std::string replace;
    std::string error;
    bool ready = false;
};
std::shared_ptr<Choice> picker;

UnicodeString label(const std::string &s)
{
    UnicodeString result;
    result.translate(AsciiString(s.c_str()));
    return result;
}

bool canSwitch()
{
    return !TheGameLogic->isInGame() || TheGameLogic->isInShellGame();
}

void show(const UnicodeString &note)
{
    if (!list) return;
    bool busy = pending.valid() || picker;
    bool available = canSwitch() && !busy;
    GadgetStaticTextSetText(status, canSwitch() ? note : TheGameText->fetch("GUI:ModsDisabled"));
    const char *order = selection.empty() ? "GUI:ModsOrderDefault" : "GUI:ModsOrderActive";
    for (const auto &mod : rows)
        if (mod.id == selection && mod.name == "Reborn Omega") order = "GUI:ModsOrderReborn";
    GadgetStaticTextSetText(priority,TheGameText->fetch(order));
    list->winEnable(available && !confirming);
    importFile->winEnable(available && !confirming);
    importFolder->winEnable(available && !confirming);
    removeButton->winEnable(available && !selection.empty());
    GadgetButtonSetText(removeButton,TheGameText->fetch(confirming ? "GUI:ModsConfirm" : "GUI:ModsRemove"));
    erase->winHide(!confirming);
    update->winHide(!available || confirming || selection.empty() || selection == Mods::running());
    cancel->winHide(!confirming && !busy);
}

void fill(const std::string &wanted, const UnicodeString &note)
{
    if (!list) return;
    confirming = false;
    filling = true;
    rows.clear();
    rows.push_back({});
    try {
        auto catalog = Mods::manager().read();
        saved = catalog.selected;
        for (const auto &mod : catalog.mods)
            if (mod.installed && mod.id != catalog.pendingRemoval) rows.push_back(mod);
    } catch (const std::exception &e) {
        saved.clear();
        GadgetListBoxReset(list);
        filling = false;
        show(label(e.what()));
        return;
    }
    GadgetListBoxReset(list);
    Int pos = 0;
    for (Int i = 0; i < Int(rows.size()); ++i) {
        const auto &m = rows[i];
        if (wanted == m.id) pos = i;
        bool active = m.id == Mods::running();
        const char *state = !m.blocker.empty() ? "GUI:ModsUnavailable" :
                            active ? "GUI:ModsRunning" : m.id == saved ? "GUI:ModsNext" : nullptr;
        Int at = GadgetListBoxAddEntryText(list,i ? label(m.name) : TheGameText->fetch("GUI:ModsVanilla"),
                                          active ? UIStyle::GOLD : UIStyle::INK,-1,0);
        if (state) GadgetListBoxAddEntryText(list,TheGameText->fetch(state),UIStyle::ACTIVE,at,1);
    }
    GadgetCheckBoxSetChecked(update,FALSE);
    selection = rows[pos].id;
    GadgetListBoxSetSelected(list,pos);
    filling = false;
    show(note);
}

#if defined(ZH_RENDERER_SDL_GPU) || !defined(_WIN32)
void SDLCALL chosen(void *user, const char *const *files, int)
{
    std::unique_ptr<std::shared_ptr<Choice>> token(static_cast<std::shared_ptr<Choice> *>(user));
    auto &reply = **token;
    std::lock_guard<std::mutex> guard(reply.mutex);
    try {
        if (!files) reply.error = SDL_GetError();
        else if (files[0]) reply.path = Mods::fs::u8path(files[0]);
    } catch (const std::exception &e) { reply.error = e.what(); }
    reply.ready = true;
}

void choose(bool folder)
{
    picker = std::make_shared<Choice>();
    auto *token = new std::shared_ptr<Choice>(picker);
    static const SDL_DialogFileFilter filters[] = {{"Mod files","zip;exe;big;gib;pak"},{"All files","*"}};
    if (folder) SDL_ShowOpenFolderDialog(chosen,token,SDL_GetKeyboardFocus(),nullptr,false);
    else SDL_ShowOpenFileDialog(chosen,token,SDL_GetKeyboardFocus(),filters,2,nullptr,false);
}

bool confirm(bool replace)
{
    WideCharAsUtf8 decline(TheGameText->fetch(replace ? "GUI:ModsCancel" : "GUI:ModsLater").str());
    WideCharAsUtf8 accept(TheGameText->fetch(replace ? "GUI:ModsReplace" : "GUI:ModsRestart").str());
    WideCharAsUtf8 message(TheGameText->fetch(replace ? "GUI:ModsUpdatePrompt" : "GUI:ModsRestartPrompt").str());
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT,0,decline.str()},
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT,1,accept.str()}
    };
    SDL_MessageBoxData prompt{};
    prompt.flags = SDL_MESSAGEBOX_INFORMATION;
    prompt.window = SDL_GetKeyboardFocus();
    prompt.title = "Generals Modernized";
    prompt.message = message.str();
    prompt.numbuttons = 2;
    prompt.buttons = buttons;
    int button = 0;
    return SDL_ShowMessageBox(&prompt,&button) && button == 1;
}
#else
void choose(bool folder)
{
    picker = std::make_shared<Choice>();
    HRESULT initialized = CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    IFileOpenDialog *dialog = nullptr;
    HRESULT result = CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog));
    if (SUCCEEDED(result)) {
        FILEOPENDIALOGOPTIONS options = 0;
        dialog->GetOptions(&options);
        dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
        result = dialog->Show(GetActiveWindow());
        IShellItem *item = nullptr;
        if (SUCCEEDED(result) && SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))) {
                picker->path = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
        dialog->Release();
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
    if (FAILED(result) && result != HRESULT_FROM_WIN32(ERROR_CANCELLED)) picker->error = "Cannot open file picker.";
    picker->ready = true;
}

bool confirm(bool replace)
{
    const UnicodeString text = TheGameText->fetch(replace ? "GUI:ModsUpdatePrompt" : "GUI:ModsRestartPrompt");
    const std::wstring prompt(text.str(), text.str() + text.getLength());
    return MessageBoxW(GetActiveWindow(),prompt.c_str(),L"Generals Modernized",
                       MB_YESNO | MB_ICONQUESTION | (replace ? MB_DEFBUTTON2 : MB_DEFBUTTON1)) == IDYES;
}
#endif

void offerRestart()
{
    if (confirm(false)) {
        Mods::requestRestart();
        TheGameEngine->setQuitting(TRUE);
    }
}
} // namespace

void OptionsModsInit()
{
    list = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ListboxMods"));
    if (!list) return;
    status = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ModsStatus"));
    priority = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ModsOrder"));
    importFile = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModImport"));
    importFolder = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModFolder"));
    removeButton = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModRemove"));
    erase = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:CheckModErase"));
    update = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:CheckModUpdate"));
    cancel = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModCancel"));
    if (!status || !priority || !importFile || !importFolder || !removeButton || !erase || !update || !cancel) {
        list = nullptr;
        return;
    }
    try {
        auto library = Mods::manager().read();
        fill(library.selected, !Mods::message().empty() ? label(Mods::message()) :
             TheGameText->fetch(library.selected == Mods::running() ? "GUI:ModsNotice" : "GUI:ModsPending"));
    } catch (const std::exception &e) { show(label(e.what())); }
}

void OptionsModsClose()
{
    list = nullptr;
    picker.reset();
    progress.cancel = true;
    if (pending.valid()) pending.wait();
    pending = {};
    rows.clear();
}

void OptionsModsUpdate()
{
    if (!list) return;
    try {
        if (picker) {
            auto reply = picker;
            std::lock_guard<std::mutex> guard(reply->mutex);
            if (!reply->ready) return;
            picker.reset();
            if (reply->path.empty()) {
                show(reply->error.empty() ? TheGameText->fetch("GUI:ModsNotice") : label(reply->error));
                return;
            }
            progress.bytes = 0;
            progress.cancel = false;
            pending = std::async(std::launch::async,[path=reply->path, replace=reply->replace] {
                return Mods::manager().importMod(path,progress,replace);
            });
        }
        if (!pending.valid()) return;
        if (pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            auto mod = pending.get();
            fill(mod.id,mod.blocker.empty() ? TheGameText->fetch("GUI:ModsImported") : label(mod.blocker));
        } else {
            auto text = TheGameText->fetch("GUI:ModsBusy");
            text.concat(label("  " + std::to_string(progress.bytes.load() / 1048576) + " MiB"));
            show(text);
        }
    } catch (const std::exception &e) { show(label(e.what())); }
}

Bool OptionsModsHandle(UnsignedInt msg, GameWindow *control, WindowMsgData row)
{
    if (!list || filling || !canSwitch()) return FALSE;
    if (control == list && (msg == GLM_SELECTED || msg == GLM_DOUBLE_CLICKED)) {
        if (size_t(row) < rows.size()) {
            const auto &m = rows[size_t(row)];
            if (selection != m.id) GadgetCheckBoxSetChecked(update,FALSE);
            selection = m.id;
            show(m.blocker.empty() ? TheGameText->fetch("GUI:ModsNotice") : label(m.blocker));
        }
        return TRUE;
    }
    if (msg != GBM_SELECTED) return FALSE;
    try {
        if (control == cancel) {
            confirming = false;
            progress.cancel = true;
            picker.reset();
            show(TheGameText->fetch("GUI:ModsNotice"));
        } else if (control == importFile || control == importFolder) {
            if (pending.valid() || picker || confirming) return TRUE;
            const bool replacing = !selection.empty() && selection != Mods::running() && GadgetCheckBoxIsChecked(update);
            if (replacing && !confirm(true)) return TRUE;
            choose(control == importFolder);
            if (replacing) picker->replace = selection;
            GadgetCheckBoxSetChecked(update,FALSE);
            show(TheGameText->fetch("GUI:ModsPicking"));
        } else if (control == removeButton && !selection.empty()) {
            bool running = selection == Mods::running();
            if (!confirming) {
                confirming = true;
                GadgetCheckBoxSetChecked(erase,FALSE);
                show(TheGameText->fetch(running ? "GUI:ModsRemovalActive" : "GUI:ModsRemoval"));
            } else {
                Mods::manager().remove(selection,GadgetCheckBoxIsChecked(erase),Mods::running());
                fill(Mods::manager().read().selected,TheGameText->fetch(running ? "GUI:ModsPending" : "GUI:ModsNotice"));
                if (running) offerRestart();
            }
        } else return FALSE;
    } catch (const std::exception &e) { show(label(e.what())); }
    return TRUE;
}

Bool OptionsModsAccept()
{
    if (!list || !canSwitch()) return TRUE;
    if (picker || pending.valid() || confirming) return FALSE;
    if (selection == saved) return TRUE;
    try {
        Mods::manager().select(selection);
        saved = selection;
        if (saved != Mods::running()) offerRestart();
        return TRUE;
    } catch (const std::exception &e) { show(label(e.what())); return FALSE; }
}

void OptionsModsDefaults()
{
    if (list && canSwitch() && !picker && !pending.valid())
        fill("",TheGameText->fetch("GUI:ModsNotice"));
}
