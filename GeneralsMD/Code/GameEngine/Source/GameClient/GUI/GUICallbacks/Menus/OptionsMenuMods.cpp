// SPDX-License-Identifier: GPL-3.0-or-later
#include "PreRTS.h"
#include "Common/GameEngine.h"
#include "Common/ModManager.h"
#include "GameClient/GadgetCheckBox.h"
#include "GameClient/GadgetComboBox.h"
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
GameWindow *list = nullptr, *status = nullptr, *priority = nullptr, *order = nullptr;
GameWindow *water = nullptr, *waterHelp = nullptr;
GameWindow *clouds = nullptr, *cloudHelp = nullptr;
GameWindow *importFile = nullptr, *importFolder = nullptr, *removeButton = nullptr;
GameWindow *erase = nullptr, *cancel = nullptr, *update = nullptr;
bool confirming = false, filling = false;
bool restartForImport = false;
std::vector<Mods::Mod> rows;
std::string selection, saved;
Mods::FilePriority savedPriority = Mods::FilePriority::Mod;
Mods::WaterRendering savedWater = Mods::WaterRendering::Automatic;
Mods::CloudRendering savedClouds = Mods::CloudRendering::Automatic;
Mods::Progress progress;
std::future<Mods::Mod> pending;

// The picker may finish on another thread, even after the layout has closed.
// Never capture a GameWindow or call the engine from that callback.
struct Choice {
    std::mutex mutex;
    Mods::fs::path path;
    std::string replace;
    Mods::FilePriority priority = Mods::FilePriority::Mod;
    Mods::WaterRendering water = Mods::WaterRendering::Automatic;
    Mods::CloudRendering clouds = Mods::CloudRendering::Automatic;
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

Mods::FilePriority filePriority()
{
    Int index = 0;
    GadgetComboBoxGetSelectedPos(priority,&index);
    return index == 1 ? Mods::FilePriority::Game : Mods::FilePriority::Mod;
}

void showPriority()
{
    const char *key = filePriority() == Mods::FilePriority::Game ? "GUI:ModsOrderGame" : "GUI:ModsOrderMod";
    GadgetStaticTextSetText(order,TheGameText->fetch(key));
}

bool preserveEffects(GameWindow *control)
{
    Int index = 0;
    GadgetComboBoxGetSelectedPos(control,&index);
    return index == 1;
}

void showEffects()
{
    GadgetStaticTextSetText(waterHelp,TheGameText->fetch(preserveEffects(water) ?
        "GUI:ModsWaterKeepHelp" : "GUI:ModsWaterAutoHelp"));
    GadgetStaticTextSetText(cloudHelp,TheGameText->fetch(preserveEffects(clouds) ?
        "GUI:ModsCloudKeepHelp" : "GUI:ModsCloudAutoHelp"));
}

void selectRow(const Mods::Mod &mod)
{
    selection = mod.id;
    GadgetCheckBoxSetChecked(update,FALSE);
    GadgetComboBoxSetSelectedPos(priority,mod.priority == Mods::FilePriority::Game ? 1 : 0);
    GadgetComboBoxSetSelectedPos(water,mod.water == Mods::WaterRendering::Preserve ? 1 : 0);
    GadgetComboBoxSetSelectedPos(clouds,mod.clouds == Mods::CloudRendering::Preserve ? 1 : 0);
    showPriority();
    showEffects();
}

bool needsRestart(const std::string &id, Mods::FilePriority preference)
{
    return id != Mods::running() || (!id.empty() && preference != Mods::current().priority);
}

void show(const UnicodeString &note)
{
    if (!list) return;
    bool busy = pending.valid() || picker;
    bool available = canSwitch() && !busy;
    UnicodeString message = canSwitch() ? note : TheGameText->fetch("GUI:ModsDisabled");
    if (available && !confirming)
        for (const auto &mod : rows)
            if (mod.id == selection && mod.name == "Reborn Omega") {
                message.concat(label(" "));
                message.concat(TheGameText->fetch("GUI:ModsOrderReborn"));
            }
    GadgetStaticTextSetText(status,message);
    list->winEnable(available && !confirming);
    priority->winEnable(available && !confirming);
    water->winEnable(available && !confirming);
    clouds->winEnable(available && !confirming);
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
        const auto *selected = catalog.find(saved);
        savedPriority = selected ? selected->priority : Mods::FilePriority::Mod;
        savedWater = selected ? selected->water : Mods::WaterRendering::Automatic;
        savedClouds = selected ? selected->clouds : Mods::CloudRendering::Automatic;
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
    selectRow(rows[pos]);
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
    static const SDL_DialogFileFilter filters[] = {{"Mod files","zip;exe;big;gib;pak;tdr"},{"All files","*"}};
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
    priority = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ComboBoxModPriority"));
    order = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ModsOrder"));
    water = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ComboBoxModWater"));
    waterHelp = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ModsWaterHelp"));
    clouds = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ComboBoxModClouds"));
    cloudHelp = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ModsCloudHelp"));
    importFile = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModImport"));
    importFolder = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModFolder"));
    removeButton = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModRemove"));
    erase = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:CheckModErase"));
    update = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:CheckModUpdate"));
    cancel = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModCancel"));
    if (!status || !priority || !order || !water || !waterHelp || !clouds || !cloudHelp ||
        !importFile || !importFolder || !removeButton || !erase || !update || !cancel) {
        list = nullptr;
        return;
    }
    restartForImport = false;
    GadgetComboBoxReset(priority);
    GadgetComboBoxAddEntry(priority,TheGameText->fetch("GUI:ModsPreferMod"),UIStyle::INK);
    GadgetComboBoxAddEntry(priority,TheGameText->fetch("GUI:ModsPreferGame"),UIStyle::INK);
    for (GameWindow *control : {water, clouds}) {
        GadgetComboBoxReset(control);
        GadgetComboBoxAddEntry(control,TheGameText->fetch("GUI:ModsWaterAuto"),UIStyle::INK);
        GadgetComboBoxAddEntry(control,TheGameText->fetch("GUI:ModsWaterKeep"),UIStyle::INK);
    }
    try {
        auto library = Mods::manager().read();
        const auto *selected = library.find(library.selected);
        const bool pendingChange = needsRestart(library.selected,selected ? selected->priority : Mods::FilePriority::Mod);
        fill(library.selected, !Mods::message().empty() ? label(Mods::message()) :
             TheGameText->fetch(pendingChange ? "GUI:ModsPending" : "GUI:ModsNotice"));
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
            pending = std::async(std::launch::async,[path=reply->path, replace=reply->replace,
                                                      preference=reply->priority, waterMode=reply->water,
                                                      cloudMode=reply->clouds] {
                return Mods::manager().importMod(path,progress,replace,preference,waterMode,cloudMode);
            });
        }
        if (!pending.valid()) return;
        if (pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            auto mod = pending.get();
            if (mod.id == Mods::running()) restartForImport = needsRestart(mod.id,mod.priority);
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
    if (control == priority && msg == GCM_SELECTED) {
        showPriority();
        return TRUE;
    }
    if ((control == water || control == clouds) && msg == GCM_SELECTED) {
        showEffects();
        return TRUE;
    }
    if (control == list && (msg == GLM_SELECTED || msg == GLM_DOUBLE_CLICKED)) {
        if (size_t(row) < rows.size()) {
            const auto &m = rows[size_t(row)];
            if (selection != m.id) selectRow(m);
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
            picker->priority = filePriority();
            picker->water = preserveEffects(water) ? Mods::WaterRendering::Preserve : Mods::WaterRendering::Automatic;
            picker->clouds = preserveEffects(clouds) ? Mods::CloudRendering::Preserve : Mods::CloudRendering::Automatic;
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
    const auto preference = filePriority();
    const auto waterMode = preserveEffects(water) ? Mods::WaterRendering::Preserve : Mods::WaterRendering::Automatic;
    const auto cloudMode = preserveEffects(clouds) ? Mods::CloudRendering::Preserve : Mods::CloudRendering::Automatic;
    const bool effectsChanged = waterMode != savedWater || cloudMode != savedClouds ||
        (selection == Mods::running() && (waterMode != Mods::current().water || cloudMode != Mods::current().clouds));
    if (selection == saved && (selection.empty() ||
        (preference == savedPriority && !effectsChanged && !restartForImport))) return TRUE;
    try {
        Mods::manager().select(selection,preference,waterMode,cloudMode);
        saved = selection;
        savedPriority = preference;
        savedWater = waterMode;
        savedClouds = cloudMode;
        restartForImport = false;
        if (needsRestart(saved,preference)) offerRestart();
        return TRUE;
    } catch (const std::exception &e) { show(label(e.what())); return FALSE; }
}

void OptionsModsDefaults()
{
    if (list && canSwitch() && !picker && !pending.valid())
        fill("",TheGameText->fetch("GUI:ModsNotice"));
}
