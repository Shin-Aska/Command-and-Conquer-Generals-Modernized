// SPDX-License-Identifier: GPL-3.0-or-later
#include "PreRTS.h"
#include "Common/GameEngine.h"
#include "Common/ModManager.h"
#include "Common/Registry.h"
#include "GameClient/GadgetCheckBox.h"
#include "GameClient/GadgetComboBox.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GameText.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/UIStyle.h"
#include "GameLogic/GameLogic.h"
#include "Lib/WideCharFns.h"
#include <future>
#include <fstream>
#include <algorithm>
#include <cstdio>
#include <mutex>
#if defined(ZH_RENDERER_SDL_GPU) || !defined(_WIN32)
#include <SDL3/SDL.h>
#else
#include <shobjidl.h>
#endif

namespace {
GameWindow *list = nullptr, *status = nullptr, *priority = nullptr, *order = nullptr;
GameWindow *water = nullptr, *waterSummary = nullptr, *waterHelp = nullptr;
GameWindow *clouds = nullptr, *cloudSummary = nullptr, *cloudHelp = nullptr;
GameWindow *bloomBox = nullptr, *bloomBoxSummary = nullptr;
Mods::EffectSummary selectedEffectSupport;
GameWindow *importFile = nullptr, *importFolder = nullptr, *removeButton = nullptr, *reclaimButton = nullptr;
GameWindow *erase = nullptr, *cancel = nullptr, *update = nullptr, *patch = nullptr;
GameWindow *profileName = nullptr, *renameButton = nullptr, *cloneButton = nullptr, *historyButton = nullptr;
GameWindow *moveButton = nullptr, *restoreDeletedButton = nullptr, *actionButton = nullptr, *keepButton = nullptr;
std::future<bool> movingMod;
bool historyMode = false;
std::vector<Mods::ProfileVersion> versionRows;
GameWindow *packageToggle = nullptr, *parentChoice = nullptr, *parentList = nullptr, *excludePath = nullptr;
GameWindow *parentAdd = nullptr, *parentRemove = nullptr, *parentUp = nullptr, *parentDown = nullptr;
GameWindow *excludeAdd = nullptr, *packagePreview = nullptr, *packageApply = nullptr, *fileSources = nullptr;
GameWindow *sourcePrevious = nullptr, *sourceNext = nullptr;
GameWindow *affectedHeading = nullptr, *affectedList = nullptr, *retainedNote = nullptr;
std::vector<std::string> previewLines;
size_t sourcePage = 0;
constexpr size_t SourcePageSize = 300;
std::vector<GameWindow *> compatibilityControls;
std::vector<Mods::Mod> parentRows;
Mods::PackageRules packageDraft;
bool packageMode = false, packageDirty = false;
bool removing = false, filling = false;
std::future<Mods::Manager::ReclaimPlan> scanningSpace;
std::optional<Mods::Manager::ReclaimPlan> reclaimPlan;
std::future<uint64_t> deletingFiles;
using DeletedMod = Mods::Manager::DeletedMod;
std::future<std::vector<DeletedMod>> scanningDeleted;
std::vector<DeletedMod> deletedRows;
bool restartForImport = false;
std::vector<Mods::Mod> rows;
std::string selection, selectedName, selectedTitle, saved;
Mods::FilePriority savedPriority = Mods::FilePriority::Mod;
Mods::WaterRendering savedWater = Mods::WaterRendering::Enabled;
Mods::CloudRendering savedClouds = Mods::CloudRendering::Enabled;
Mods::BloomBoxRendering savedBloomBox = Mods::BloomBoxRendering::Enabled;
Mods::Progress progress;
std::future<Mods::Mod> pending;
enum class Operation { Import, Clone, Patch, Configure, Restore, RestoreDeleted, UndoRemoval };
Operation operation = Operation::Import;
std::future<Mods::PackagePreview> pendingPreview;
std::future<Mods::Manager::Selection> checkingAcceptance;
std::optional<Mods::Manager::Selection> verifiedAcceptance;
std::string verifyingId;
Mods::FilePriority verifyingPriority=Mods::FilePriority::Mod;
Mods::WaterRendering verifyingWater=Mods::WaterRendering::Enabled;
Mods::CloudRendering verifyingClouds=Mods::CloudRendering::Enabled;
Mods::BloomBoxRendering verifyingBloomBox=Mods::BloomBoxRendering::Enabled;
// Standalone profiles share a preview by digest. Two profiles using the same
// files can inherit different effects, so cache layered previews by profile.
std::map<std::string,std::optional<Mods::EffectSummary>> effectChecks;
Mods::Progress effectProgress;
std::future<Mods::EffectSummary> checkingEffects;
std::string checkingKey, selectedDigest;
bool layeredSelection = false;

// The picker may finish on another thread, even after the layout has closed.
// Never capture a GameWindow or call the engine from that callback.
struct Choice {
    std::mutex mutex;
    Mods::fs::path path;
    std::string target, targetName;
    bool patch = false, rules = false, move = false;
    Mods::FilePriority priority = Mods::FilePriority::Mod;
    Mods::WaterRendering water = Mods::WaterRendering::Enabled;
    Mods::CloudRendering clouds = Mods::CloudRendering::Enabled;
    Mods::BloomBoxRendering bloomBox = Mods::BloomBoxRendering::Enabled;
    std::string error;
    bool ready = false;
};
std::shared_ptr<Choice> picker;

bool modsBusy()
{
    return pending.valid() || pendingPreview.valid() || checkingAcceptance.valid() || picker ||
           scanningSpace.valid() || scanningDeleted.valid() || deletingFiles.valid() || movingMod.valid();
}

bool reviewing()
{
    return removing || reclaimPlan || !deletedRows.empty();
}

void clearReview()
{
    removing = false;
    reclaimPlan.reset();
    deletedRows.clear();
}

const DeletedMod *selectedDeleted()
{
    if (deletedRows.empty()) return nullptr;
    Int pos = -1;
    GadgetListBoxGetSelected(affectedList,&pos);
    return size_t(pos)<deletedRows.size() ? &deletedRows[pos] : nullptr;
}

void resetReviewList(size_t count)
{
    GadgetListBoxReset(affectedList);
    if (count > size_t(GadgetListBoxGetListLength(affectedList)))
        GadgetListBoxSetListLength(affectedList,Int(count));
}

UnicodeString label(const std::string &s)
{
    std::vector<WideChar> text(s.size()+1);
    WideCharFromUtf8(s.c_str(),text.data(),text.size());
    return UnicodeString(text.data());
}

UnicodeString spaceMessage(const UnicodeString &format, uint64_t bytes)
{
    const char *units[] = {"B","KiB","MiB","GiB","TiB"};
    double size = double(bytes);
    int unit = 0;
    while (size >= 1024 && unit < 4) { size /= 1024; ++unit; }
    char amount[48];
    std::snprintf(amount,sizeof(amount),"%.*f %s",unit ? 2 : 0,size,units[unit]);
    UnicodeString message;
    message.format(format,label(amount).str());
    return message;
}

// Preserve an explicit name. The entry starts with the selected label, so
// an immediate Clone should still leave the two rows distinguishable.
std::string cloneName(const std::string &entered)
{
    if (entered != selectedName) return entered;
    const std::u16string original(label(entered).str());
    for (size_t n = 2; ; ++n) {
        const std::string suffix = " (" + std::to_string(n) + ")";
        auto prefix = original.substr(0, 96 - suffix.size());
        if (!prefix.empty() && prefix.back() >= 0xd800 && prefix.back() <= 0xdbff) prefix.pop_back();
        const std::string candidate = WideCharAsUtf8(prefix.c_str()).str() + suffix;
        if (std::none_of(rows.begin(), rows.end(), [&](const Mods::Mod &m) { return m.label() == candidate; }))
            return candidate;
    }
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
    return index == 1 ? Mods::WaterRendering::Disabled : Mods::WaterRendering::Enabled;
}

Mods::CloudRendering cloudRendering()
{
    Int index = 0;
    GadgetComboBoxGetSelectedPos(clouds,&index);
    return index == 1 ? Mods::CloudRendering::Disabled : Mods::CloudRendering::Enabled;
}

Mods::BloomBoxRendering bloomBoxRendering()
{
    Int index = 0;
    GadgetComboBoxGetSelectedPos(bloomBox,&index);
    return index == 1 ? Mods::BloomBoxRendering::Disabled : Mods::BloomBoxRendering::Enabled;
}

const std::string &effectKey()
{
    return layeredSelection ? selection : selectedDigest;
}

void finishEffectCheck()
{
    if (!checkingEffects.valid()) return;
    try { effectChecks[checkingKey] = checkingEffects.get(); }
    catch (const std::exception &) {
        if (!effectProgress.cancel) effectChecks[checkingKey] = std::nullopt;
    }
}

std::optional<Mods::EffectSummary> selectedEffects()
{
    if (selection.empty()) return {};
    const std::string language = GetRegistryLanguage().str();
    if (selection == Mods::running() && filePriority() == Mods::current().priority)
        return Mods::current().effectSummary(language);
    const auto found = effectChecks.find(effectKey());
    if (found != effectChecks.end()) return found->second;
    if (!checkingEffects.valid()) {
        try {
            checkingKey = effectKey();
            effectProgress.cancel = false;
            effectProgress.bytes = 0;
            checkingEffects = std::async(std::launch::async,[copy=Mods::manager(),id=selection,language,layered=layeredSelection] {
                // Resolve parents and exclusions only for profiles that need them.
                if (layered) return copy.preview(id,{},false,&effectProgress).mount.effectSummary(language);
                return Mods::inspectEffects(copy.content(id),language);
            });
        } catch (const std::exception &) { effectChecks[effectKey()] = std::nullopt; }
    }
    return {};
}

void enableEffects(bool editable)
{
    // The Vanilla row also sets the defaults for imports that have not been scanned yet.
    const bool importing = selection.empty();
    water->winEnable(editable && (importing || selectedEffectSupport.supportsWater()));
    clouds->winEnable(editable && (importing || selectedEffectSupport.supportsClouds()));
    bloomBox->winEnable(editable && (importing || selectedEffectSupport.bloomBox));
}

void showEffects()
{
    const auto detected = selectedEffects();
    UnicodeString reflections, texture, lighting;
    if (selection.empty()) {
        reflections = TheGameText->fetch("GUI:ModsWaterBeforeImport");
        texture = TheGameText->fetch("GUI:ModsCloudBeforeImport");
        lighting = TheGameText->fetch("GUI:ModsBloomBoxBeforeImport");
    } else if (!detected) {
        const bool failed = effectChecks.count(effectKey()) != 0;
        reflections = TheGameText->fetch(failed ? "GUI:ModsWaterUnavailable" : "GUI:ModsWaterChecking");
        texture = TheGameText->fetch(failed ? "GUI:ModsCloudUnavailable" : "GUI:ModsCloudChecking");
        lighting = TheGameText->fetch(failed ? "GUI:ModsBloomBoxUnavailable" : "GUI:ModsBloomBoxChecking");
    } else {
        const unsigned layers = detected->water.layers;
        if (!layers) reflections = TheGameText->fetch("GUI:ModsWaterNone");
        else if (layers == 1) reflections = TheGameText->fetch("GUI:ModsWaterLayer");
        else reflections.format(TheGameText->fetch("GUI:ModsWaterLayers"),int(layers));
        texture = TheGameText->fetch(detected->cloudTexture ? "GUI:ModsCloudTexture" : "GUI:ModsCloudNone");
        lighting = TheGameText->fetch(detected->bloomBox ? "GUI:ModsBloomBoxHelp" : "GUI:ModsBloomBoxNone");
    }
    GadgetStaticTextSetText(waterSummary,reflections);
    GadgetStaticTextSetText(cloudSummary,texture);
    GadgetStaticTextSetText(bloomBoxSummary,lighting);
    selectedEffectSupport = detected.value_or(Mods::EffectSummary{});
    enableEffects(canSwitch() && !modsBusy() && !reviewing());

    GadgetStaticTextSetText(waterHelp,TheGameText->fetch("GUI:ModsWaterHelp"));
    const auto cloudNote = TheGameText->fetch(selectedEffectSupport.modernClouds ?
        "GUI:ModsCloudBloomBoxHelp" : "GUI:ModsCloudHelp");
    GadgetStaticTextSetText(cloudHelp,cloudNote);
    clouds->winSetTooltip(cloudNote);
}

std::string packageLabel(const std::string &digest)
{
    for (const auto &mod : rows) if (mod.digest == digest) return mod.label()+" ["+digest.substr(0,8)+"]";
    return digest.substr(0,12);
}

std::string parentLabel(const Mods::PackageRequirement &parent)
{
    std::string text=packageLabel(parent.digest);
    if (!parent.ruleStamp.empty()) {
        try {
            const auto expected=Mods::serializeRules(Mods::manager().packageRules(parent.digest,parent.ruleStamp));
            for (const auto &mod:rows) if (!mod.id.empty() && mod.digest==parent.digest &&
                Mods::serializeRules(Mods::manager().profileRules(mod.id))==expected) {text=mod.label();break;}
        } catch (const std::exception &) {
            // A draft may refer to an unavailable recipe. Keep its identifier
            // visible; the resolver reports the complete dependency chain.
        }
        text+=" [rules "+parent.ruleStamp.substr(0,8)+"]";
    }
    return text;
}

void showPackageDraft()
{
    if (!parentList) return;
    previewLines.clear();sourcePage=0;
    GadgetListBoxReset(fileSources);
    GadgetListBoxReset(parentList);
    for (const auto &parent : packageDraft.requirements)
        GadgetListBoxAddEntryText(parentList,label(parentLabel(parent)),UIStyle::INK,-1,0);
    for (const auto &exclude : packageDraft.exclusions)
        GadgetListBoxAddEntryText(parentList,label("- "+exclude.path+" ("+packageLabel(exclude.package)+")"),UIStyle::INK,-1,0);
}

void resetPackageDraft()
{
    packageDraft = {};
    parentRows.clear();
    packageDirty = false;
    if (!parentChoice) return;
    GadgetComboBoxReset(parentChoice);
    GadgetListBoxReset(fileSources);
    previewLines.clear(); sourcePage = 0;
    if (!selection.empty()) {
        packageDraft = Mods::manager().profileRules(selection);
        if (historyMode) {
            versionRows = Mods::manager().history(selection);
            for (const auto &version : versionRows)
                GadgetComboBoxAddEntry(parentChoice,label((version.rules.version.empty() ? "Version" : version.rules.version)+" ["+version.fingerprint.substr(0,12)+"]"),UIStyle::INK);
            if (!versionRows.empty()) GadgetComboBoxSetSelectedPos(parentChoice,0);
            showPackageDraft();
            return;
        }
        for (const auto &mod : rows) if (!mod.id.empty() && mod.id != selection) {
            parentRows.push_back(mod);
            GadgetComboBoxAddEntry(parentChoice,label(mod.label()),UIStyle::INK);
        }
        if (!parentRows.empty()) GadgetComboBoxSetSelectedPos(parentChoice,0);
    }
    showPackageDraft();
}

void showSourcePage()
{
    GadgetListBoxReset(fileSources);
    const size_t start = sourcePage*SourcePageSize;
    const size_t end = std::min(start+SourcePageSize,previewLines.size());
    for (size_t i=start; i<end; ++i) GadgetListBoxAddEntryText(fileSources,label(previewLines[i]),UIStyle::INK,-1,0);
}

void displayPackagePreview(const Mods::PackagePreview &preview)
{
    previewLines.clear(); sourcePage = 0;
    const auto previous = Mods::manager().profileRules(selection);
    auto describeOrder = [](const Mods::PackageRules &rules) {
        std::string text;
        for (const auto &parent : rules.requirements) text += parentLabel(parent)+" > ";
        return text+packageLabel(rules.digest);
    };
    previewLines.push_back("Previous direct order: "+describeOrder(previous));
    previewLines.push_back("Proposed direct order: "+describeOrder(packageDraft));
    for (const auto &version : preview.order) previewLines.push_back("Resolved layer: "+packageLabel(version.digest)+" [rules "+version.ruleStamp.substr(0,8)+"] "+version.version);
    for (const auto &exclude : packageDraft.exclusions) previewLines.push_back("Exclude: "+packageLabel(exclude.package)+" / "+exclude.path);
    for (const auto &conflict : preview.conflicts)
        previewLines.push_back(conflict);
    for (const auto &entry : preview.mount.sources) {
        auto text = entry.first+" <- "+packageLabel(entry.second);
        const auto origins = preview.mount.fileOrigins.find(entry.first);
        if (origins != preview.mount.fileOrigins.end() && !origins->second.empty()) {
            text += " / "+Mods::fs::path(origins->second.front()).filename().u8string();
            for (size_t i=1; i<origins->second.size(); ++i) text += " > "+Mods::fs::path(origins->second[i]).filename().u8string();
        }
        auto overridden = preview.mount.overrides.find(entry.first);
        if (overridden != preview.mount.overrides.end() && overridden->second.size() > 1) {
            text += " (overrides";
            for (size_t i=1; i<overridden->second.size(); ++i) text += " "+packageLabel(overridden->second[i]);
            text += ")";
        }
        previewLines.push_back(std::move(text));
    }
    showSourcePage();
}

void showPackageFailure(const std::string &text)
{
    if (!packageMode || !fileSources) return;
    // A full chain can exceed the two-line status area. Keep every character
    // reviewable in short scrolling rows and in the metadata preview export.
    previewLines.clear(); sourcePage=0;
    for (size_t offset=0; offset<text.size();) {
        size_t end=std::min(offset+40,text.size());
        while(end>offset && end<text.size() && (static_cast<unsigned char>(text[end])&0xc0)==0x80) --end;
        if(end==offset) end=std::min(offset+40,text.size());
        previewLines.push_back(text.substr(offset,end-offset));offset=end;
    }
    showSourcePage();
}

void startPackagePreview()
{
    finishEffectCheck();
    progress.cancel = false;
    progress.bytes = 0;
    const auto id = selection;
    const auto draft = packageDraft;
    pendingPreview = std::async(std::launch::async,[id,draft] { return Mods::manager().preview(id,draft,false,&progress); });
}

void selectRow(const Mods::Mod &mod, bool keepSettings = false)
{
    selection = mod.id;
    selectedName = mod.label();
    selectedTitle = mod.name;
    if (profileName) GadgetTextEntrySetText(profileName,label(selectedName));
    selectedDigest = mod.digest;
    GadgetCheckBoxSetChecked(update,FALSE);
    GadgetCheckBoxSetChecked(patch,FALSE);
    if (!keepSettings) {
        GadgetComboBoxSetSelectedPos(priority,mod.priority == Mods::FilePriority::Game ? 1 : 0);
        GadgetComboBoxSetSelectedPos(water,mod.water == Mods::WaterRendering::Disabled ? 1 : 0);
        GadgetComboBoxSetSelectedPos(clouds,mod.clouds == Mods::CloudRendering::Disabled ? 1 : 0);
        GadgetComboBoxSetSelectedPos(bloomBox,mod.bloomBox == Mods::BloomBoxRendering::Disabled ? 1 : 0);
    }
    resetPackageDraft();
    layeredSelection = !packageDraft.requirements.empty();
    if (checkingEffects.valid() && checkingKey != effectKey()) effectProgress.cancel = true;
    showPriority();
    showEffects();
}

bool needsRestart(const std::string &id, Mods::FilePriority preference)
{
    return id != Mods::running() || (!id.empty() && preference != Mods::current().priority);
}

void showReview(bool available)
{
    const char *heading = "GUI:ModsAffected", *help = "GUI:ModsRetainedVersions";
    const char *action = "GUI:ModsConfirm", *back = "GUI:ModsKeep";
    if (!deletedRows.empty()) {
        heading = "GUI:ModsDeletedHeading";
        help = "GUI:ModsDeletedChoose";
        action = "GUI:ModsDeletedConfirm";
        back = "GUI:ModsRestoreBack";
        const auto *mod = selectedDeleted();
        if (!mod || mod->state==DeletedMod::Unavailable) available = false;
        if (mod) switch (mod->state) {
            case DeletedMod::WithProfile: help = "GUI:ModsDeletedProfile"; break;
            case DeletedMod::ModOnly: help = "GUI:ModsDeletedFiles"; break;
            case DeletedMod::Unavailable: help = "GUI:ModsDeletedUnavailable"; break;
            case DeletedMod::PendingRemoval:
                action = "GUI:ModsUndoRemoval";
                help = "GUI:ModsDeletedPending";
                break;
        }
    } else if (reclaimPlan) {
        action = "GUI:ModsReclaimConfirm";
        back = "GUI:ModsReclaimKeep";
        help = "GUI:ModsReclaimNote";
    }
    if (affectedHeading) GadgetStaticTextSetText(affectedHeading,reclaimPlan ?
        spaceMessage(TheGameText->fetch("GUI:ModsReclaimHeading"),reclaimPlan->bytes) : TheGameText->fetch(heading));
    if (retainedNote) GadgetStaticTextSetText(retainedNote,TheGameText->fetch(help));
    GadgetButtonSetText(actionButton,TheGameText->fetch(action));
    GadgetButtonSetText(keepButton,TheGameText->fetch(back));
    actionButton->winEnable(available);
}

void show(const UnicodeString &note = {})
{
    if (!list) return;
    const bool busy = modsBusy();
    const bool confirming = reviewing();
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
    if (available && !confirming && note.isEmpty() && selectedTitle == "Reborn Omega") {
        message.concat(label(" "));
        message.concat(TheGameText->fetch("GUI:ModsOrderReborn"));
    }
    GadgetStaticTextSetText(status,message);
    if (auto *accept=TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonAccept"))) {
        GadgetButtonSetText(accept,TheGameText->fetch(checkingAcceptance.valid() ? "GUI:ModsVerifying" : "GUI:Accept"));
        accept->winEnable(!busy && !confirming && !packageDirty);
    }
    if (auto *defaults=TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonDefaults")))
        defaults->winEnable(!busy && !confirming);
    list->winEnable(available && !confirming);
    priority->winEnable(available && !confirming);
    enableEffects(available && !confirming);
    importFile->winEnable(available && !confirming);
    importFolder->winEnable(available && !confirming);
    GadgetButtonSetText(importFile,TheGameText->fetch(patching ? "GUI:ModsPatchFile" : "GUI:ModsImport"));
    GadgetButtonSetText(importFolder,TheGameText->fetch(patching ? "GUI:ModsPatchFolder" : "GUI:ModsFolder"));
    removeButton->winEnable(available && !confirming && !selection.empty());
    if (moveButton) moveButton->winEnable(available && !confirming && !packageDirty &&
                                         !selection.empty() && selection!=Mods::running());
    for (auto *control : {profileName, renameButton, cloneButton, historyButton})
        if (control) control->winEnable(available && !confirming && !selection.empty());
    GadgetButtonSetText(removeButton,TheGameText->fetch("GUI:ModsRemove"));
    erase->winHide(!removing);
    for (auto *control : {update,patch}) {
        control->winHide(removing);
        control->winEnable(available && !confirming && !selection.empty() && selection != Mods::running());
    }
    GadgetButtonSetText(cancel,TheGameText->fetch("GUI:ModsCancel"));
    const bool cancellable = (busy && !deletingFiles.valid()) || packageDirty;
    cancel->winHide(!cancellable);
    const bool canReview = available && !confirming && !packageDirty && affectedList && affectedHeading && retainedNote;
    if (restoreDeletedButton) restoreDeletedButton->winEnable(canReview);
    if (reclaimButton) {
        reclaimButton->winHide(cancellable || (confirming && keepButton==cancel));
        reclaimButton->winEnable(canReview);
    }
    if (actionButton!=removeButton) actionButton->winHide(!confirming);
    if (keepButton!=cancel || confirming) keepButton->winHide(!confirming);
    if (confirming) showReview(available);
    const bool showAffected = confirming && affectedList;
    for (auto *control : {affectedHeading, affectedList, retainedNote})
        if (control) control->winHide(!showAffected);
    for (auto *control : compatibilityControls) control->winHide(packageMode || showAffected);
    if (packageToggle) {
        packageToggle->winHide(showAffected);
        packageToggle->winEnable(available && !confirming);
        GadgetButtonSetText(packageToggle,TheGameText->fetch(packageMode ? "GUI:ModsEffects" : "GUI:ModsPackages"));
    }
    for (auto *control : {parentChoice,parentList,excludePath,parentAdd,parentRemove,parentUp,parentDown,
                           excludeAdd,packagePreview,packageApply,fileSources,sourcePrevious,sourceNext}) if (control) {
        control->winHide(!packageMode || showAffected);
        control->winEnable(available && !selection.empty() && !confirming);
    }
    if (packageApply) packageApply->winEnable(available && !selection.empty() && selection != Mods::running() && packageDirty);
    if (sourcePrevious) sourcePrevious->winEnable(available && sourcePage > 0);
    if (sourceNext) sourceNext->winEnable(available && (sourcePage+1)*SourcePageSize < previewLines.size());
    if (historyMode && packageMode) {
        for (auto *control : {parentRemove,parentUp,parentDown,excludePath,excludeAdd,packagePreview,packageApply,sourcePrevious,sourceNext})
            if (control) control->winHide(true);
        GadgetButtonSetText(parentAdd,TheGameText->fetch("GUI:ModsRestoreVersion"));
        parentAdd->winEnable(available && !selection.empty() && selection != Mods::running() && !versionRows.empty());
    } else if (parentAdd) GadgetButtonSetText(parentAdd,TheGameText->fetch("GUI:ModsParentAdd"));
    if (packageMode) {
        GadgetButtonSetText(importFile,TheGameText->fetch("GUI:ModsImportRules"));
        GadgetButtonSetText(importFolder,TheGameText->fetch("GUI:ModsExportRules"));
    }
}

void fill(const std::string &wanted, const UnicodeString &note = {}, bool keepSettings = false)
{
    if (!list) return;
    clearReview();
    filling = true;
    rows.clear();
    rows.push_back({});
    try {
        auto catalog = Mods::manager().read();
        saved = catalog.selected;
        const auto *selected = catalog.find(saved);
        savedPriority = selected ? selected->priority : Mods::FilePriority::Mod;
        savedWater = selected ? selected->water : Mods::WaterRendering::Enabled;
        savedClouds = selected ? selected->clouds : Mods::CloudRendering::Enabled;
        savedBloomBox = selected ? selected->bloomBox : Mods::BloomBoxRendering::Enabled;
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
        Int at = GadgetListBoxAddEntryText(list,i ? label(m.label()) : TheGameText->fetch("GUI:ModsVanilla"),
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
    static const SDL_DialogFileFilter filters[] = {{"Mod files","zip;rar;rar5;7z;exe;sfx;run;big;gib;pak;tdr;ctr"},{"All files","*"}};
    static const SDL_DialogFileFilter rules[] = {{"Package rules","ini"},{"All files","*"}};
    if (folder) SDL_ShowOpenFolderDialog(chosen,token,SDL_GetKeyboardFocus(),nullptr,false);
    else SDL_ShowOpenFileDialog(chosen,token,SDL_GetKeyboardFocus(),packageMode ? rules : filters,2,nullptr,false);
}

bool confirm(const UnicodeString &text, const char *action = nullptr)
{
    WideCharAsUtf8 decline(TheGameText->fetch(action ? "GUI:ModsCancel" : "GUI:ModsLater").str());
    WideCharAsUtf8 accept(TheGameText->fetch(action ? action : "GUI:ModsRestart").str());
    // The full list of affected profiles can exceed the log converter's 1 KiB buffer.
    std::vector<char> message(size_t(text.getLength()) * 3 + 1);
    WideCharToUtf8(text.str(), message.data(), message.size());
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT,0,decline.str()},
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT,1,accept.str()}
    };
    SDL_MessageBoxData prompt{};
    prompt.flags = SDL_MESSAGEBOX_INFORMATION;
    prompt.window = SDL_GetKeyboardFocus();
    prompt.title = "Generals Modernized";
    prompt.message = message.data();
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
        if (!folder) {
            const COMDLG_FILTERSPEC mods[]={{L"Mod data",L"*.zip;*.rar;*.rar5;*.7z;*.exe;*.sfx;*.run;*.big;*.gib;*.pak;*.tdr;*.ctr"},{L"All files",L"*.*"}};
            const COMDLG_FILTERSPEC rules[]={{L"Package rules",L"*.ini"},{L"All files",L"*.*"}};
            dialog->SetFileTypes(2,packageMode ? rules : mods);
        }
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

std::vector<Mods::Mod> affectedProfiles(const std::string &id)
{
    std::vector<Mods::Mod> result;
    const auto catalog = Mods::manager().read();
    const auto *profile = catalog.find(id);
    if (!profile) return result;
    for (const auto &affected : Mods::manager().affectedProfiles(profile->digest)) {
        if (const auto *mod = catalog.find(affected)) result.push_back(*mod);
    }
    return result;
}

UnicodeString retentionNotice(const std::string &id)
{
    auto result = TheGameText->fetch("GUI:ModsRetainedVersions");
    result.concat(label("\n\n"));
    result.concat(TheGameText->fetch("GUI:ModsAffected"));
    for (const auto &mod : affectedProfiles(id)) result.concat(label("\n" + mod.label()));
    return result;
}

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
    cloudSummary = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ModsCloudSummary"));
    cloudHelp = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ModsCloudHelp"));
    bloomBox = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ComboBoxModBloomBox"));
    bloomBoxSummary = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ModsBloomBoxSummary"));
    importFile = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModImport"));
    importFolder = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModFolder"));
    removeButton = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModRemove"));
    reclaimButton = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModReclaim"));
    erase = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:CheckModErase"));
    update = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:CheckModUpdate"));
    patch = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:CheckModPatch"));
    cancel = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModCancel"));
    if (!status || !priority || !order || !water || !waterSummary || !waterHelp || !clouds || !cloudSummary || !cloudHelp ||
        !bloomBox || !bloomBoxSummary || !importFile || !importFolder || !removeButton || !erase || !update || !patch || !cancel) {
        list = nullptr;
        return;
    }
    profileName = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:TextEntryModName"));
    renameButton = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModRename"));
    cloneButton = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModClone"));
    historyButton = TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonModHistory"));
    historyMode = false;
    auto window = [](const char *name) { return TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY(name)); };
    moveButton = window("OptionsMenu.wnd:ButtonModMove");
    restoreDeletedButton = window("OptionsMenu.wnd:ButtonModRestoreDeleted");
    actionButton = window("OptionsMenu.wnd:ButtonModConfirm");
    keepButton = window("OptionsMenu.wnd:ButtonModKeep");
    // Older layouts use the original Remove and Cancel slots for confirmation.
    if (!actionButton || !keepButton) { actionButton = removeButton; keepButton = cancel; }
    packageToggle = window("OptionsMenu.wnd:ButtonModPackages");
    parentChoice = window("OptionsMenu.wnd:ComboBoxModParent");
    parentList = window("OptionsMenu.wnd:ListboxModParents");
    excludePath = window("OptionsMenu.wnd:TextEntryModExclude");
    parentAdd = window("OptionsMenu.wnd:ButtonModParentAdd");
    parentRemove = window("OptionsMenu.wnd:ButtonModParentRemove");
    parentUp = window("OptionsMenu.wnd:ButtonModParentUp");
    parentDown = window("OptionsMenu.wnd:ButtonModParentDown");
    excludeAdd = window("OptionsMenu.wnd:ButtonModExclude");
    packagePreview = window("OptionsMenu.wnd:ButtonModPreview");
    packageApply = window("OptionsMenu.wnd:ButtonModApplyRules");
    fileSources = window("OptionsMenu.wnd:ListboxModSources");
    sourcePrevious = window("OptionsMenu.wnd:ButtonModSourcePrevious");
    sourceNext = window("OptionsMenu.wnd:ButtonModSourceNext");
    affectedHeading = window("OptionsMenu.wnd:GroupHeadingModsAffected");
    affectedList = window("OptionsMenu.wnd:ListboxModAffected");
    retainedNote = window("OptionsMenu.wnd:ModsRetainedVersions");
    compatibilityControls = {priority,order,water,waterSummary,waterHelp,clouds,cloudSummary,cloudHelp,
        bloomBox,bloomBoxSummary,window("OptionsMenu.wnd:GroupHeadingModsBloomBox"),
        window("OptionsMenu.wnd:GroupHeadingModsPriority"),window("OptionsMenu.wnd:GroupHeadingModsWater"),window("OptionsMenu.wnd:GroupHeadingModsClouds")};
    compatibilityControls.erase(std::remove(compatibilityControls.begin(),compatibilityControls.end(),nullptr),compatibilityControls.end());
    packageMode = false;
    restartForImport = false;
    GadgetComboBoxReset(priority);
    GadgetComboBoxAddEntry(priority,TheGameText->fetch("GUI:ModsPreferMod"),UIStyle::INK);
    GadgetComboBoxAddEntry(priority,TheGameText->fetch("GUI:ModsPreferGame"),UIStyle::INK);
    GadgetComboBoxReset(water);
    GadgetComboBoxAddEntry(water,TheGameText->fetch("GUI:ModsWaterEnabled"),UIStyle::INK);
    GadgetComboBoxAddEntry(water,TheGameText->fetch("GUI:ModsWaterDisabled"),UIStyle::INK);
    GadgetComboBoxReset(clouds);
    GadgetComboBoxAddEntry(clouds,TheGameText->fetch("GUI:ModsCloudEnabled"),UIStyle::INK);
    GadgetComboBoxAddEntry(clouds,TheGameText->fetch("GUI:ModsCloudDisabled"),UIStyle::INK);
    GadgetComboBoxReset(bloomBox);
    GadgetComboBoxAddEntry(bloomBox,TheGameText->fetch("GUI:ModsBloomBoxEnabled"),UIStyle::INK);
    GadgetComboBoxAddEntry(bloomBox,TheGameText->fetch("GUI:ModsBloomBoxDisabled"),UIStyle::INK);
    try {
        auto library = Mods::manager().read();
        const auto *selected = library.find(library.selected);
        const bool pendingChange = needsRestart(library.selected,selected ? selected->priority : Mods::FilePriority::Mod);
        fill(library.selected, !Mods::message().empty() ? label(Mods::message()) :
             pendingChange ? TheGameText->fetch("GUI:ModsPending") : UnicodeString());
    } catch (const std::exception &e) { showPackageFailure(e.what()); show(label(e.what())); }
}

void OptionsModsClose()
{
    list = nullptr;
    progress.cancel = true;
    verifiedAcceptance.reset();
    effectProgress.cancel = true;
    finishEffectCheck();
    effectChecks.clear();
    picker.reset();
    if (pending.valid()) pending.wait();
    if (pendingPreview.valid()) pendingPreview.wait();
    if (checkingAcceptance.valid()) checkingAcceptance.wait();
    if (scanningSpace.valid()) scanningSpace.wait();
    if (scanningDeleted.valid()) scanningDeleted.wait();
    if (deletingFiles.valid()) deletingFiles.wait();
    if (movingMod.valid()) movingMod.wait();
    movingMod = {};
    scanningSpace = {};
    scanningDeleted = {};
    deletingFiles = {};
    clearReview();
    checkingAcceptance = {};
    pendingPreview = {};
    pending = {};
    rows.clear();
}

void OptionsModsUpdate()
{
    if (!list) return;
    try {
        // Leaving Mods dismisses a preview without confirming its action.
        if (reviewing() && list->winGetParent()->winIsHidden()) {
            clearReview();
            show();
        }
        if (movingMod.valid()) {
            if (movingMod.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                const bool clean = movingMod.get();
                show(TheGameText->fetch(clean ? "GUI:ModsMoved" : "GUI:ModsMoveLeftovers"));
            } else {
                auto text = TheGameText->fetch("GUI:ModsMoving");
                text.concat(label("  " + std::to_string(progress.bytes.load() / 1048576) + " MiB"));
                show(text);
            }
            return;
        }
        if (scanningDeleted.valid()) {
            if (scanningDeleted.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            if (progress.cancel) {
                scanningDeleted = {};
                show();
                return;
            }
            auto found = scanningDeleted.get();
            if (found.empty()) {
                show(TheGameText->fetch("GUI:ModsDeletedEmpty"));
                return;
            }
            resetReviewList(found.size());
            std::map<std::string,int> counts;
            for (const auto &mod : found) ++counts[mod.name];
            for (const auto &mod : found) {
                auto name = mod.name;
                if (counts[name]>1) name += " ["+mod.id.substr(0,8)+"]";
                GadgetListBoxAddEntryText(affectedList,label(name),UIStyle::INK,-1,0);
            }
            deletedRows = std::move(found);
            GadgetListBoxSetSelected(affectedList,deletedRows.size()==1 ? 0 : -1);
            show(TheGameText->fetch("GUI:ModsDeletedPrompt"));
            return;
        }
        if (scanningSpace.valid()) {
            if (scanningSpace.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            if (progress.cancel) {
                scanningSpace = {};
                show();
                return;
            }
            auto plan = scanningSpace.get();
            if (!plan.bytes) {
                show(TheGameText->fetch("GUI:ModsReclaimEmpty"));
                return;
            }
            resetReviewList(plan.profiles.size());
            for (const auto &name : plan.profiles)
                GadgetListBoxAddEntryText(affectedList,label(name),UIStyle::INK,-1,0);
            reclaimPlan = std::move(plan);
            show(TheGameText->fetch("GUI:ModsReclaimPrompt"));
            return;
        }
        if (deletingFiles.valid()) {
            if (deletingFiles.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            show(spaceMessage(TheGameText->fetch("GUI:ModsReclaimDone"),deletingFiles.get()));
            return;
        }
        if (checkingAcceptance.valid()) {
            if (checkingAcceptance.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            try { verifiedAcceptance.emplace(checkingAcceptance.get()); }
            catch (const std::exception &e) {
                verifiedAcceptance.reset();
                const bool cancelled=progress.cancel.load();
                if (!cancelled) { packageMode=true;historyMode=false; }
                showPackageFailure(e.what());show(label(e.what()));
                if (!cancelled) {
                    auto *tab=TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:TabMods"));
                    auto *parent=TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:OptionsMenuParent"));
                    if (tab && parent) TheWindowManager->winSendSystemMsg(parent,GBM_SELECTED,(WindowMsgData)tab,tab->winGetWindowId());
                }
                return;
            }
            if (progress.cancel.load()) {
                verifiedAcceptance.reset();
                show(label("Profile verification cancelled."));
                return;
            }
            show();
            auto *accept=TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:ButtonAccept"));
            auto *parent=TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:OptionsMenuParent"));
            if (!accept || !parent) {verifiedAcceptance.reset();show(label("Options closed before verification completed."));return;}
            TheWindowManager->winSendSystemMsg(parent,GBM_SELECTED,(WindowMsgData)accept,accept->winGetWindowId());
            return;
        }
        if (pendingPreview.valid()) {
            if (pendingPreview.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            displayPackagePreview(pendingPreview.get());
            show(TheGameText->fetch("GUI:ModsRulesDraft"));
        }
        if (checkingEffects.valid() && checkingEffects.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            finishEffectCheck();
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
            if (reply->move) {
                UnicodeString prompt;
                prompt.format(TheGameText->fetch("GUI:ModsMovePrompt"),label(reply->targetName).str());
                prompt.concat(label(Mods::manager().content(reply->target).u8string()));
                prompt.concat(TheGameText->fetch("GUI:ModsMoveTo"));
                prompt.concat(label(reply->path.u8string()));
                if (!confirm(prompt,"GUI:ModsMove")) { show(); return; }
                finishEffectCheck();
                progress.cancel = false;
                progress.bytes = 0;
                movingMod = std::async(std::launch::async,[reply] {
                    return Mods::manager().moveMod(reply->target,reply->path,progress);
                });
                show(TheGameText->fetch("GUI:ModsMoving"));
                return;
            }
            if (reply->rules) {
                if (Mods::fs::file_size(reply->path) > 1024*1024) throw std::runtime_error("Package rules are too large.");
                std::ifstream in(reply->path,std::ios::binary);
                if (!in) throw std::runtime_error("Cannot read package rules.");
                const auto definitions = Mods::parseRuleBundle(std::string(std::istreambuf_iterator<char>(in),{}));
                for (size_t i=0; i+1<definitions.size(); ++i) Mods::manager().definePackage(definitions[i]);
                const auto &imported = definitions.back();
                if (imported.digest != selectedDigest) {
                    Mods::manager().definePackage(imported);
                    show(label("Installed package definition. Select its profile to inspect it."));
                    return;
                }
                packageDraft = imported;
                packageDirty = true;
                showPackageDraft();
                startPackagePreview();
                show(TheGameText->fetch("GUI:ModsRulesDraft"));
                return;
            }
            if (reply->patch) {
                UnicodeString prompt;
                prompt.format(TheGameText->fetch("GUI:ModsPatchPrompt"),label(reply->path.filename().u8string()).str(),
                              label(reply->targetName).str());
                prompt.concat(label("\n"));
                prompt.concat(retentionNotice(reply->target));
                if (!confirm(prompt,"GUI:ModsPatch")) {
                    show();
                    return;
                }
            }
            finishEffectCheck();
            progress.bytes = 0;
            progress.cancel = false;
            operation = reply->patch ? Operation::Patch : Operation::Import;
            pending = std::async(std::launch::async,[reply] {
                if (reply->patch) return Mods::manager().applyPatch(reply->target,reply->path,progress);
                return Mods::manager().importMod(reply->path,progress,reply->target,reply->priority,
                                                 reply->water,reply->clouds,reply->bloomBox);
            });
        }
        if (!pending.valid()) return;
        const bool restoring = operation==Operation::RestoreDeleted || operation==Operation::UndoRemoval;
        if (pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            Mods::Mod mod;
            try { mod = pending.get(); }
            catch (const std::exception &) {
                if (!restoring || !progress.cancel) throw;
                show(TheGameText->fetch("GUI:ModsRestoreCancelled"));
                return;
            }
            effectChecks.erase(mod.digest);
            effectChecks.erase(mod.id);
            const bool patching = operation == Operation::Patch;
            if (mod.id == Mods::running() || (patching && mod.id == saved))
                restartForImport = needsRestart(mod.id,mod.priority);
            const char *success = "GUI:ModsImported";
            if (restoring) {
                packageMode = historyMode = false;
                success = operation==Operation::UndoRemoval ? "GUI:ModsRemovalUndone" : "GUI:ModsRestored";
            } else if (operation == Operation::Configure || operation == Operation::Restore) {
                packageDirty = false;
                restartForImport = true;
                success = operation == Operation::Restore ? "GUI:ModsVersionRestored" : "GUI:ModsRulesApplied";
            } else if (patching) {
                success = mod.digest == selectedDigest ? "GUI:ModsUnchanged" : "GUI:ModsPatched";
            } else if (operation == Operation::Clone) {
                success = "GUI:ModsCloned";
            }
            fill(mod.id,mod.blocker.empty() ? TheGameText->fetch(success) : label(mod.blocker),patching);
        } else {
            auto text = TheGameText->fetch(restoring ? "GUI:ModsRestoring" :
                                           operation == Operation::Patch ? "GUI:ModsPatching" : "GUI:ModsBusy");
            text.concat(label("  " + std::to_string(progress.bytes.load() / 1048576) + " MiB"));
            show(text);
        }
    } catch (const std::exception &e) { showPackageFailure(e.what()); show(label(e.what())); }
}

Bool OptionsModsHandle(UnsignedInt msg, GameWindow *control, WindowMsgData row)
{
    if (!list || filling) return FALSE;
    if (checkingAcceptance.valid()) {
        if (msg==GBM_SELECTED && (control==cancel ||
            control->winGetWindowId()==NAMEKEY("OptionsMenu.wnd:ButtonBack"))) {
            progress.cancel=true;
            show(TheGameText->fetch("GUI:ModsVerifying"));
        }
        return TRUE;
    }
    if (!canSwitch()) return FALSE;
    if (control == affectedList && (msg == GLM_SELECTED || msg == GLM_DOUBLE_CLICKED)) {
        if (!deletedRows.empty()) show(TheGameText->fetch("GUI:ModsDeletedPrompt"));
        // Removal and cleanup lists are informational. Highlighting a single
        // row would imply cleanup only deletes that row.
        else if (reviewing() && Int(row)>=0) GadgetListBoxSetSelected(affectedList,-1);
        return TRUE;
    }
    if (control == priority && msg == GCM_SELECTED) {
        showPriority();
        showEffects();
        return TRUE;
    }
    if ((control == water || control == clouds || control == bloomBox) && msg == GCM_SELECTED) {
        showEffects();
        return TRUE;
    }
    if (control == fileSources && msg == GLM_SELECTED) {
        const size_t index = sourcePage*SourcePageSize+size_t(row);
        if (index < previewLines.size()) show(label(previewLines[index]));
        return TRUE;
    }
    if (control == list && (msg == GLM_SELECTED || msg == GLM_DOUBLE_CLICKED)) {
        if (modsBusy() || reviewing()) return TRUE;
        if (size_t(row) < rows.size()) {
            const auto &m = rows[size_t(row)];
            if (selection != m.id) selectRow(m);
            show(label(m.blocker));
        }
        return TRUE;
    }
    if (msg != GBM_SELECTED) return FALSE;
    if (modsBusy() && control != cancel) return TRUE;
    try {
        const bool confirming = reviewing();
        if (control == renameButton || control == cloneButton) {
            if (pending.valid() || picker || confirming || selection.empty() || !profileName) return TRUE;
            const auto entered=GadgetTextEntryGetText(profileName);
            const WideCharAsUtf8 name(entered.str());
            const std::string text = name.str();
            if (control == renameButton) {
                const auto renamed = Mods::manager().rename(selection,text);
                fill(renamed.id,TheGameText->fetch("GUI:ModsRenamed"),true);
            } else {
                finishEffectCheck();
                progress.cancel = false;
                progress.bytes = 0;
                operation = Operation::Clone;
                const auto source = selection;
                pending = std::async(std::launch::async,[source,copyName = cloneName(text)] {
                    return Mods::manager().clone(source,copyName,progress);
                });
                show(TheGameText->fetch("GUI:ModsBusy"));
            }
        } else if (control == historyButton) {
            historyMode = !historyMode;
            packageMode = true;
            resetPackageDraft();
            show(TheGameText->fetch("GUI:ModsHistoryHelp"));
        } else if (control == packageToggle) {
            historyMode = false;
            packageMode = !packageMode;
            resetPackageDraft();
            show();
        } else if (control == parentAdd) {
            if (historyMode) {
                Int pos = 0; GadgetComboBoxGetSelectedPos(parentChoice,&pos);
                if (size_t(pos) >= versionRows.size()) return TRUE;
                const auto fingerprint = versionRows[pos].fingerprint;
                const auto id = selection;
                finishEffectCheck(); progress.cancel = false; progress.bytes = 0;
                operation = Operation::Restore;
                pending = std::async(std::launch::async,[id,fingerprint] { return Mods::manager().restore(id,fingerprint,progress); });
                show(TheGameText->fetch("GUI:ModsBusy")); return TRUE;
            }
            Int pos = 0; GadgetComboBoxGetSelectedPos(parentChoice,&pos);
            if (size_t(pos) >= parentRows.size()) return TRUE;
            const auto &parent = parentRows[pos];
            if (std::any_of(packageDraft.requirements.begin(),packageDraft.requirements.end(),[&](const Mods::PackageRequirement &r){return r.digest == parent.digest;})) return TRUE;
            packageDraft.requirements.push_back(Mods::manager().pin(parent.id));
            packageDraft.ordered = true;
            packageDirty = true;
            showPackageDraft(); show(TheGameText->fetch("GUI:ModsRulesDraft"));
        } else if (control == parentRemove || control == parentUp || control == parentDown) {
            Int pos = -1; GadgetListBoxGetSelected(parentList,&pos);
            if (pos < 0) return TRUE;
            const size_t index = size_t(pos);
            auto &requirements = packageDraft.requirements;
            if (index < requirements.size()) {
                if (control == parentRemove) requirements.erase(requirements.begin()+index);
                else if (control == parentUp && index > 0) std::swap(requirements[index],requirements[index-1]);
                else if (control == parentDown && index+1 < requirements.size()) std::swap(requirements[index],requirements[index+1]);
                packageDraft.ordered = true;
            } else if (control == parentRemove && index-requirements.size() < packageDraft.exclusions.size())
                packageDraft.exclusions.erase(packageDraft.exclusions.begin()+index-requirements.size());
            packageDirty = true; showPackageDraft(); show(TheGameText->fetch("GUI:ModsRulesDraft"));
        } else if (control == excludeAdd) {
            Int pos = 0; GadgetComboBoxGetSelectedPos(parentChoice,&pos);
            if (size_t(pos) >= parentRows.size()) return TRUE;
            const auto entered=GadgetTextEntryGetText(excludePath);
            const WideCharAsUtf8 path(entered.str());
            packageDraft.exclusions.push_back({parentRows[pos].digest,Mods::key(path.str())});
            packageDirty = true; showPackageDraft(); show(TheGameText->fetch("GUI:ModsRulesDraft"));
        } else if (control == sourcePrevious || control == sourceNext) {
            if (control == sourcePrevious && sourcePage > 0) --sourcePage;
            else if (control == sourceNext && (sourcePage+1)*SourcePageSize < previewLines.size()) ++sourcePage;
            showSourcePage();
            show(label("Files "+std::to_string(sourcePage*SourcePageSize+1)+"-"+
                       std::to_string(std::min((sourcePage+1)*SourcePageSize,previewLines.size()))+
                       " / "+std::to_string(previewLines.size())));
        } else if (control == packagePreview) {
            startPackagePreview(); show(TheGameText->fetch("GUI:ModsRulesDraft"));
        } else if (control == packageApply) {
            finishEffectCheck();
            const auto id = selection;
            const auto draft = packageDraft;
            progress.cancel = false;
            progress.bytes = 0;
            operation = Operation::Configure;
            pending = std::async(std::launch::async,[id,draft] {
                Mods::manager().configure(id,draft,&progress);
                try { Mods::manager().definePackage(draft); } catch (const std::exception &) {}
                const auto library = Mods::manager().read();
                return *library.find(id);
            });
            show(TheGameText->fetch("GUI:ModsBusy"));
        } else if (control == update || control == patch) {
            auto *other = control == patch ? update : patch;
            if (GadgetCheckBoxIsChecked(control) && GadgetCheckBoxIsChecked(other))
                GadgetCheckBoxSetChecked(other,FALSE);
            show();
        } else if (control == keepButton && confirming) {
            clearReview();
            show();
        } else if (control == cancel) {
            clearReview();
            progress.cancel = true;
            picker.reset();
            if (packageDirty) resetPackageDraft();
            show();
        } else if (control == importFile || control == importFolder) {
            if (pending.valid() || picker || confirming) return TRUE;
            if (packageMode) {
                if (selection.empty()) return TRUE;
                if (control == importFolder) {
                    const auto target = Mods::manager().profile(selection)/"PackageRules.ini";
                    Mods::manager().exportRules(selection,packageDraft,previewLines);
                    show(label("Saved rules without assets: "+target.u8string()));
                } else {
                    choose(false); picker->rules = true;
                    show(TheGameText->fetch("GUI:ModsPicking"));
                }
                return TRUE;
            }
            const bool editable = !selection.empty() && selection != Mods::running();
            const bool replacing = editable && GadgetCheckBoxIsChecked(update);
            const bool patching = editable && GadgetCheckBoxIsChecked(patch);
            if (replacing) {
                auto prompt = TheGameText->fetch("GUI:ModsUpdatePrompt");
                prompt.concat(label("\n")); prompt.concat(retentionNotice(selection));
                if (!confirm(prompt,"GUI:ModsReplace")) return TRUE;
            }
            choose(control == importFolder);
            picker->priority = filePriority();
            picker->water = waterRendering();
            picker->clouds = cloudRendering();
            picker->bloomBox = bloomBoxRendering();
            if (replacing || patching) {
                picker->target = selection;
                picker->targetName = selectedName;
                picker->patch = patching;
            }
            GadgetCheckBoxSetChecked(update,FALSE);
            show(TheGameText->fetch("GUI:ModsPicking"));
        } else if (control == moveButton && !confirming && !packageDirty && !selection.empty() &&
                   selection!=Mods::running()) {
            choose(true);
            picker->move = true;
            picker->target = selection;
            picker->targetName = selectedName;
            show(TheGameText->fetch("GUI:ModsMoveFolder"));
        } else if (control == restoreDeletedButton && !confirming && !packageDirty) {
            progress.cancel = false;
            scanningDeleted = std::async(std::launch::async,[] { return Mods::manager().deletedMods(&progress); });
            show(TheGameText->fetch("GUI:ModsDeletedScan"));
        } else if (control == actionButton && !deletedRows.empty()) {
            const auto *mod = selectedDeleted();
            if (!mod || mod->state==DeletedMod::Unavailable) return TRUE;
            finishEffectCheck();
            progress.cancel = false;
            progress.bytes = 0;
            operation = mod->state==DeletedMod::PendingRemoval ? Operation::UndoRemoval : Operation::RestoreDeleted;
            pending = std::async(std::launch::async,[id=mod->id] {
                return Mods::manager().restoreDeleted(id,progress);
            });
            clearReview();
            show(TheGameText->fetch("GUI:ModsRestoring"));
        } else if (control == reclaimButton && !confirming && !packageDirty) {
            progress.cancel = false;
            scanningSpace = std::async(std::launch::async,[] { return Mods::manager().reclaimable(&progress); });
            show(TheGameText->fetch("GUI:ModsReclaimScan"));
        } else if (control == actionButton && reclaimPlan) {
            deletingFiles = std::async(std::launch::async,[plan = *reclaimPlan] {
                Mods::manager().reclaim(plan);
                return plan.bytes;
            });
            reclaimPlan.reset();
            show(TheGameText->fetch("GUI:ModsReclaimBusy"));
        } else if (control == actionButton && removing) {
            const bool running = selection==Mods::running();
            finishEffectCheck();
            Mods::manager().remove(selection,GadgetCheckBoxIsChecked(erase),Mods::running());
            fill(Mods::manager().read().selected,TheGameText->fetch(running ? "GUI:ModsRemovalPending" : "GUI:ModsRemoved"));
            if (running) offerRestart();
        } else if (control == erase && removing) {
            show(TheGameText->fetch(GadgetCheckBoxIsChecked(erase) ? "GUI:ModsEraseWarning" :
                                    selection==Mods::running() ? "GUI:ModsRemovalActive" : "GUI:ModsRemoval"));
        } else if (control == removeButton && !confirming && !selection.empty()) {
            auto prompt = TheGameText->fetch(selection==Mods::running() ? "GUI:ModsRemovalActive" : "GUI:ModsRemoval");
            if (affectedList) {
                const auto linked = affectedProfiles(selection);
                resetReviewList(linked.size());
                for (const auto &mod : linked)
                    GadgetListBoxAddEntryText(affectedList, label(mod.label()),
                                              mod.id == selection ? UIStyle::GOLD : UIStyle::INK, -1, 0);
            } else {
                prompt.concat(label(" "));
                prompt.concat(retentionNotice(selection));
            }
            removing = true;
            GadgetCheckBoxSetChecked(erase, FALSE);
            show(prompt);
        } else return FALSE;
    } catch (const std::exception &e) { showPackageFailure(e.what()); show(label(e.what())); }
    return TRUE;
}

Bool OptionsModsAccept()
{
    if (!list || !canSwitch()) return TRUE;
    if (modsBusy() || reviewing() || packageDirty) return FALSE;
    const auto preference = filePriority();
    const auto waterMode = waterRendering();
    const auto cloudMode = cloudRendering();
    const auto bloomBoxMode = bloomBoxRendering();
    const bool effectsChanged = waterMode != savedWater || cloudMode != savedClouds || bloomBoxMode != savedBloomBox ||
        (selection == Mods::running() && (waterMode != Mods::current().water || cloudMode != Mods::current().clouds ||
                                         bloomBoxMode != Mods::current().bloomBox));
    if (selection == saved && (selection.empty() ||
        (preference == savedPriority && !effectsChanged && !restartForImport))) return TRUE;
    try {
        if (!verifiedAcceptance) {
            verifyingId=selection;verifyingPriority=preference;verifyingWater=waterMode;verifyingClouds=cloudMode;
            verifyingBloomBox=bloomBoxMode;
            progress.cancel=false;progress.bytes=0;
            const auto id=selection;
            const auto copy=Mods::manager();
            checkingAcceptance=std::async(std::launch::async,[copy,id,preference,waterMode,cloudMode,bloomBoxMode] {
                return copy.verifySelection(id,preference,waterMode,cloudMode,bloomBoxMode,progress);
            });
            show(TheGameText->fetch("GUI:ModsVerifying"));
            return FALSE;
        }
        if (verifyingId!=selection || verifyingPriority!=preference || verifyingWater!=waterMode ||
            verifyingClouds!=cloudMode || verifyingBloomBox!=bloomBoxMode) {
            verifiedAcceptance.reset();show(label("Selection changed. Accept again to verify it."));return FALSE;
        }
        auto checked=std::move(*verifiedAcceptance);verifiedAcceptance.reset();
        Mods::manager().select(std::move(checked));
        saved = selection;
        savedPriority = preference;
        savedWater = waterMode;
        savedClouds = cloudMode;
        savedBloomBox = bloomBoxMode;
        restartForImport = false;
        if (needsRestart(saved,preference)) offerRestart();
        return TRUE;
    } catch (const std::exception &e) {
        verifiedAcceptance.reset();packageMode=true;historyMode=false;
        showPackageFailure(e.what());show(label(e.what()));
        auto *tab=TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:TabMods"));
        auto *parent=TheWindowManager->winGetWindowFromId(nullptr,NAMEKEY("OptionsMenu.wnd:OptionsMenuParent"));
        if(tab && parent) TheWindowManager->winSendSystemMsg(parent,GBM_SELECTED,(WindowMsgData)tab,tab->winGetWindowId());
        return FALSE;
    }
}

void OptionsModsDefaults()
{
    if (list && canSwitch() && !modsBusy() && !reviewing())
        fill("");
}
