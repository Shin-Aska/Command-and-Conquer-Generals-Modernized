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
GameWindow *water = nullptr, *waterSummary = nullptr, *waterHelp = nullptr;
GameWindow *clouds = nullptr, *cloudHelp = nullptr;
GameWindow *importFile = nullptr, *importFolder = nullptr, *removeButton = nullptr;
GameWindow *erase = nullptr, *cancel = nullptr, *update = nullptr, *patch = nullptr;
bool confirming = false, filling = false;
bool restartForImport = false;
std::vector<Mods::Mod> rows;
std::string selection, selectedName, saved;
Mods::FilePriority savedPriority = Mods::FilePriority::Mod;
Mods::WaterRendering savedWater = Mods::WaterRendering::Automatic;
Mods::CloudRendering savedClouds = Mods::CloudRendering::Automatic;
Mods::Progress progress;
std::future<Mods::Mod> pending;
bool pendingPatch = false;
// Inspect inactive mods off the UI thread, once per content digest while
// the page is open. A late result belongs to its own row, never the next one.
std::map<std::string,std::optional<Mods::WaterOverlay>> waterChecks;
std::future<Mods::WaterOverlay> checkingWater;
std::string checkingDigest, selectedDigest;

// The picker may finish on another thread, even after the layout has closed.
// Never capture a GameWindow or call the engine from that callback.
struct Choice {
    std::mutex mutex;
    Mods::fs::path path;
    std::string target, targetName;
    bool patch = false;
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

Mods::WaterRendering waterRendering()
{
    Int index = 0;
    GadgetComboBoxGetSelectedPos(water,&index);
    if (index == 2) return Mods::WaterRendering::DisableReflections;
    if (index == 1) return Mods::WaterRendering::Preserve;
    return Mods::WaterRendering::Automatic;
}

Mods::CloudRendering cloudRendering()
{
    Int index = 0;
    GadgetComboBoxGetSelectedPos(clouds,&index);
    return index == 1 ? Mods::CloudRendering::Preserve : Mods::CloudRendering::Automatic;
}

void finishWaterCheck()
{
    if (!checkingWater.valid()) return;
    try { waterChecks[checkingDigest] = checkingWater.get(); }
    catch (const std::exception &) { waterChecks[checkingDigest] = std::nullopt; }
}

std::optional<Mods::WaterOverlay> selectedWater()
{
    if (selection.empty()) return {};
    if (selection == Mods::running() && filePriority() == Mods::current().priority)
        return Mods::current().waterSummary();
    const auto found = waterChecks.find(selectedDigest);
    if (found != waterChecks.end()) return found->second;
    if (!checkingWater.valid()) {
        try {
            const auto path = Mods::manager().content(selection);
            checkingDigest = selectedDigest;
            checkingWater = std::async(std::launch::async,[path] { return Mods::inspectWater(path); });
        } catch (const std::exception &) { waterChecks[selectedDigest] = std::nullopt; }
    }
    return {};
}

void showEffects()
{
    const auto detected = selectedWater();
    UnicodeString summary;
    if (selection.empty()) summary = TheGameText->fetch("GUI:ModsWaterBeforeImport");
    else if (!detected) summary = TheGameText->fetch(waterChecks.count(selectedDigest) ?
        "GUI:ModsWaterUnavailable" : "GUI:ModsWaterChecking");
    else if (!detected->layers) summary = TheGameText->fetch("GUI:ModsWaterNone");
    else if (detected->layers == 1) summary = TheGameText->fetch("GUI:ModsWaterLayer");
    else summary.format(TheGameText->fetch("GUI:ModsWaterLayers"),int(detected->layers));
    GadgetStaticTextSetText(waterSummary,summary);

    const auto mode = waterRendering();
    const char *help = "GUI:ModsWaterAutoHelp";
    if (mode == Mods::WaterRendering::Preserve) help = "GUI:ModsWaterKeepHelp";
    else if (mode == Mods::WaterRendering::DisableReflections) help = "GUI:ModsWaterDisableHelp";
    else if (detected) help = detected->streaks ? "GUI:ModsWaterStreakHelp" :
        detected->replaceModern ? "GUI:ModsWaterModernHelp" : "GUI:ModsWaterUnchanged";
    GadgetStaticTextSetText(waterHelp,TheGameText->fetch(help));
    GadgetStaticTextSetText(cloudHelp,TheGameText->fetch(cloudRendering() == Mods::CloudRendering::Preserve ?
        "GUI:ModsCloudKeepHelp" : "GUI:ModsCloudAutoHelp"));
}

void selectRow(const Mods::Mod &mod, bool keepSettings = false)
{
    selection = mod.id;
    selectedName = mod.name;
    selectedDigest = mod.digest;
    GadgetCheckBoxSetChecked(update,FALSE);
    GadgetCheckBoxSetChecked(patch,FALSE);
    if (!keepSettings) {
        GadgetComboBoxSetSelectedPos(priority,mod.priority == Mods::FilePriority::Game ? 1 : 0);
        GadgetComboBoxSetSelectedPos(water,mod.water == Mods::WaterRendering::DisableReflections ? 2 :
                                          mod.water == Mods::WaterRendering::Preserve ? 1 : 0);
        GadgetComboBoxSetSelectedPos(clouds,mod.clouds == Mods::CloudRendering::Preserve ? 1 : 0);
    }
    showPriority();
    showEffects();
}

bool needsRestart(const std::string &id, Mods::FilePriority preference)
{
    return id != Mods::running() || (!id.empty() && preference != Mods::current().priority);
}

void show(const UnicodeString &note = {})
{
    if (!list) return;
    bool busy = pending.valid() || picker;
    bool available = canSwitch() && !busy;
    const bool patching = GadgetCheckBoxIsChecked(patch);
    UnicodeString message = canSwitch() ? note : TheGameText->fetch("GUI:ModsDisabled");
    if (message.isEmpty()) {
        if (!selection.empty() && selection == Mods::running())
            message = TheGameText->fetch("GUI:ModsRunningNotice");
        else if (patching) message = TheGameText->fetch("GUI:ModsPatchHelp");
        else if (GadgetCheckBoxIsChecked(update)) message = TheGameText->fetch("GUI:ModsUpdateHelp");
        else message = TheGameText->fetch("GUI:ModsNotice");
    }
    if (available && !confirming && selectedName == "Reborn Omega") {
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
    GadgetButtonSetText(importFile,TheGameText->fetch(patching ? "GUI:ModsPatchFile" : "GUI:ModsImport"));
    GadgetButtonSetText(importFolder,TheGameText->fetch(patching ? "GUI:ModsPatchFolder" : "GUI:ModsFolder"));
    removeButton->winEnable(available && !selection.empty());
    GadgetButtonSetText(removeButton,TheGameText->fetch(confirming ? "GUI:ModsConfirm" : "GUI:ModsRemove"));
    erase->winHide(!confirming);
    for (auto *control : {update,patch}) {
        control->winHide(!available || confirming);
        control->winEnable(available && !confirming && !selection.empty() && selection != Mods::running());
    }
    cancel->winHide(!confirming && !busy);
}

void fill(const std::string &wanted, const UnicodeString &note = {}, bool keepSettings = false)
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
    selectRow(rows[pos],keepSettings && rows[pos].id == selection);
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

bool confirm(const UnicodeString &text, const char *action = nullptr)
{
    WideCharAsUtf8 decline(TheGameText->fetch(action ? "GUI:ModsCancel" : "GUI:ModsLater").str());
    WideCharAsUtf8 accept(TheGameText->fetch(action ? action : "GUI:ModsRestart").str());
    WideCharAsUtf8 message(text.str());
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

bool confirm(const UnicodeString &text, const char *action = nullptr)
{
    const std::wstring prompt(text.str(), text.str() + text.getLength());
    return MessageBoxW(GetActiveWindow(),prompt.c_str(),L"Generals Modernized",
                       MB_YESNO | MB_ICONQUESTION | (action ? MB_DEFBUTTON2 : MB_DEFBUTTON1)) == IDYES;
}
#endif

void offerRestart()
{
    if (confirm(TheGameText->fetch("GUI:ModsRestartPrompt"))) {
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
    waterSummary = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ModsWaterSummary"));
    waterHelp = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ModsWaterHelp"));
    clouds = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ComboBoxModClouds"));
    cloudHelp = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ModsCloudHelp"));
    importFile = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModImport"));
    importFolder = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModFolder"));
    removeButton = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModRemove"));
    erase = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:CheckModErase"));
    update = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:CheckModUpdate"));
    patch = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:CheckModPatch"));
    cancel = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModCancel"));
    if (!status || !priority || !order || !water || !waterSummary || !waterHelp || !clouds || !cloudHelp ||
        !importFile || !importFolder || !removeButton || !erase || !update || !patch || !cancel) {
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
    GadgetComboBoxAddEntry(water,TheGameText->fetch("GUI:ModsWaterDisable"),UIStyle::INK);
    try {
        auto library = Mods::manager().read();
        const auto *selected = library.find(library.selected);
        const bool pendingChange = needsRestart(library.selected,selected ? selected->priority : Mods::FilePriority::Mod);
        fill(library.selected, !Mods::message().empty() ? label(Mods::message()) :
             pendingChange ? TheGameText->fetch("GUI:ModsPending") : UnicodeString());
    } catch (const std::exception &e) { show(label(e.what())); }
}

void OptionsModsClose()
{
    list = nullptr;
    finishWaterCheck();
    waterChecks.clear();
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
        if (checkingWater.valid() && checkingWater.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            finishWaterCheck();
            showEffects();
        }
        if (picker) {
            auto reply = picker;
            std::lock_guard<std::mutex> guard(reply->mutex);
            if (!reply->ready) return;
            picker.reset();
            if (reply->path.empty()) {
                show(label(reply->error));
                return;
            }
            if (reply->patch) {
                UnicodeString prompt;
                prompt.format(TheGameText->fetch("GUI:ModsPatchPrompt"),label(reply->path.filename().u8string()).str(),
                              label(reply->targetName).str());
                if (!confirm(prompt,"GUI:ModsPatch")) {
                    show();
                    return;
                }
            }
            finishWaterCheck();
            progress.bytes = 0;
            progress.cancel = false;
            pendingPatch = reply->patch;
            pending = std::async(std::launch::async,[reply] {
                if (reply->patch) return Mods::manager().applyPatch(reply->target,reply->path,progress);
                return Mods::manager().importMod(reply->path,progress,reply->target,reply->priority,
                                                 reply->water,reply->clouds);
            });
        }
        if (!pending.valid()) return;
        if (pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            auto mod = pending.get();
            waterChecks.erase(mod.digest);
            if (mod.id == Mods::running() || (pendingPatch && mod.id == saved))
                restartForImport = needsRestart(mod.id,mod.priority);
            const char *success = "GUI:ModsImported";
            if (pendingPatch) success = mod.digest == selectedDigest ? "GUI:ModsUnchanged" : "GUI:ModsPatched";
            fill(mod.id,mod.blocker.empty() ? TheGameText->fetch(success) : label(mod.blocker),pendingPatch);
        } else {
            auto text = TheGameText->fetch(pendingPatch ? "GUI:ModsPatching" : "GUI:ModsBusy");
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
        showEffects();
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
            show(label(m.blocker));
        }
        return TRUE;
    }
    if (msg != GBM_SELECTED) return FALSE;
    try {
        if (control == update || control == patch) {
            auto *other = control == patch ? update : patch;
            if (GadgetCheckBoxIsChecked(control) && GadgetCheckBoxIsChecked(other))
                GadgetCheckBoxSetChecked(other,FALSE);
            show();
        } else if (control == cancel) {
            confirming = false;
            progress.cancel = true;
            picker.reset();
            show();
        } else if (control == importFile || control == importFolder) {
            if (pending.valid() || picker || confirming) return TRUE;
            const bool editable = !selection.empty() && selection != Mods::running();
            const bool replacing = editable && GadgetCheckBoxIsChecked(update);
            const bool patching = editable && GadgetCheckBoxIsChecked(patch);
            if (replacing && !confirm(TheGameText->fetch("GUI:ModsUpdatePrompt"),"GUI:ModsReplace")) return TRUE;
            choose(control == importFolder);
            picker->priority = filePriority();
            picker->water = waterRendering();
            picker->clouds = cloudRendering();
            if (replacing || patching) {
                picker->target = selection;
                picker->targetName = selectedName;
                picker->patch = patching;
            }
            GadgetCheckBoxSetChecked(update,FALSE);
            show(TheGameText->fetch("GUI:ModsPicking"));
        } else if (control == removeButton && !selection.empty()) {
            bool running = selection == Mods::running();
            if (!confirming) {
                confirming = true;
                GadgetCheckBoxSetChecked(erase,FALSE);
                show(TheGameText->fetch(running ? "GUI:ModsRemovalActive" : "GUI:ModsRemoval"));
            } else {
                finishWaterCheck();
                Mods::manager().remove(selection,GadgetCheckBoxIsChecked(erase),Mods::running());
                fill(Mods::manager().read().selected,running ? TheGameText->fetch("GUI:ModsPending") : UnicodeString());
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
    const auto waterMode = waterRendering();
    const auto cloudMode = cloudRendering();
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
        fill("");
}
