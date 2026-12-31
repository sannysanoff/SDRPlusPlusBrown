#include <imgui.h>
#include <utils/flog.h>
#include <module.h>
#include <gui/gui.h>
#include <gui/style.h>
#include <core.h>
#include <radio_interface.h>
#include <signal_path/signal_path.h>
#include <vector>
#include <gui/tuner.h>
#include <gui/file_dialogs.h>
#include <utils/freq_formatting.h>
#include <gui/dialogs/dialog_box.h>
#include <fstream>
#include <unordered_map>
#include "utils/wstr.h"
#include "frequency_manager.h"
#include "scanner.h"
#include "../../radio/src/radio_module_interface.h"

SDRPP_MOD_INFO{
    /* Name:            */ "frequency_manager",
    /* Description:     */ "Frequency manager module for SDR++",
    /* Author:          */ "Ryzerth;Zimm",
    /* Version:         */ 0, 3, 0,
    /* Max instances    */ 1
};

static ConfigManager config;

std::unordered_map<int, std::string> demodModeList;
std::unordered_map<std::string, int> demodModeListRev;
std::string demodModeListTxt;

enum {
    BOOKMARK_DISP_MODE_OFF,
    BOOKMARK_DISP_MODE_TOP,
    BOOKMARK_DISP_MODE_BOTTOM,
    _BOOKMARK_DISP_MODE_COUNT
};

const char* bookmarkDisplayModesTxt = "Off\0Top\0Bottom\0";


ConfigManager &getFrequencyManagerConfig() {
    return config;
}

class FrequencyManagerModule : public ModuleManager::Instance, public TransientBookmarkManager {
public:
    FrequencyManagerModule(std::string name) {
        this->name = name;


        fftRedrawHandler.ctx = this;
        fftRedrawHandler.handler = fftRedraw;
        inputHandler.ctx = this;
        inputHandler.handler = fftInput;

        gui::menu.registerEntry(name, menuHandler, this, NULL);
        gui::waterfall.onFFTRedraw.bindHandler(&fftRedrawHandler);
        gui::waterfall.onInputProcess.bindHandler(&inputHandler);
    }

    void *getInterface(const char *name) override {
        if (!strcmp(name, "TransientBookmarkManager")) {
            return (TransientBookmarkManager*)this;
        }
        return nullptr;
    }

    const char *getModesList() override {
        updateModeList(getRadioForVfo(""));
        return demodModeListTxt.c_str();
    }

    ~FrequencyManagerModule() {
        gui::menu.removeEntry(name);
        gui::waterfall.onFFTRedraw.unbindHandler(&fftRedrawHandler);
        gui::waterfall.onInputProcess.unbindHandler(&inputHandler);
    }

    void postInit() override {
        config.acquire();
        std::string selList = config.conf["selectedList"];
        bookmarkDisplayMode = config.conf["bookmarkDisplayMode"];
        config.release();

        refreshLists();
        loadByName(selList);
        refreshWaterfallBookmarks(true);
    }

    void enable() override {
        enabled = true;
    }

    void disable() override {
        enabled = false;
    }

    bool isEnabled() override {
        return enabled;
    }

    std::string handleDebugCommand(const std::string& cmd, const std::string& args) override {
        if (cmd == "get_lists") {
            json lists = json::array();
            for (const auto& listName : listNames) {
                lists.push_back(listName);
            }
            return json{{"lists", lists}}.dump();
        }
        if (cmd == "get_current_list") {
            return json{{"current_list", selectedListName}}.dump();
        }
        if (cmd == "set_current_list") {
            if (std::find(listNames.begin(), listNames.end(), args) != listNames.end()) {
                loadByName(args);
                config.acquire();
                config.conf["selectedList"] = selectedListName;
                config.release(true);
                return json{{"status", "ok"}, {"current_list", selectedListName}}.dump();
            }
            return json{{"error", "list not found: " + args}}.dump();
        }
        if (cmd == "get_bookmarks") {
            json bms = json::array();
            for (const auto& [name, bm] : bookmarks) {
                json bookmark;
                bookmark["name"] = name;
                bookmark["frequency"] = bm.frequency;
                bookmark["bandwidth"] = bm.bandwidth;
                auto radio = getRadioForVfo(bm.vfoName);
                updateModeList(radio);
                int demodId = resolveDemodId(bm, radio);
                int modeIdx = (radio != nullptr && demodId >= 0) ? radio->getDemodIndex(demodId) : bm.modeIndex;
                if (demodId < 0) {
                    bookmark["mode"] = "Unspecified";
                } else if (radio != nullptr && demodModeList.count(demodId) && modeIdx >= 0) {
                    bookmark["mode"] = demodModeList[demodId];
                } else {
                    bookmark["mode"] = "Unknown";
                }
                bookmark["mode_index"] = modeIdx;
                bookmark["mode_id"] = demodId;
                bookmark["vfo"] = bm.vfoName;
                bookmark["vfo_available"] = bm.vfoName.empty() || sigpath::vfoManager.vfoExists(bm.vfoName);
                bms.push_back(bookmark);
            }
            return json{{"bookmarks", bms}, {"list", selectedListName}}.dump();
        }
        if (cmd == "add_bookmark") {
            size_t pos1 = args.find('|');
            if (pos1 == std::string::npos) {
                return json{{"error", "invalid format. Use: name|frequency|bandwidth|mode"}}.dump();
            }
            size_t pos2 = args.find('|', pos1 + 1);
            if (pos2 == std::string::npos) {
                return json{{"error", "invalid format. Use: name|frequency|bandwidth|mode"}}.dump();
            }
            size_t pos3 = args.find('|', pos2 + 1);
            if (pos3 == std::string::npos) {
                return json{{"error", "invalid format. Use: name|frequency|bandwidth|mode"}}.dump();
            }
            std::string bmName = args.substr(0, pos1);
            std::string freqStr = args.substr(pos1 + 1, pos2 - pos1 - 1);
            std::string bwStr = args.substr(pos2 + 1, pos3 - pos2 - 1);
            std::string modeStr = args.substr(pos3 + 1);
            if (bmName.empty()) {
                return json{{"error", "bookmark name cannot be empty"}}.dump();
            }
            if (bookmarks.find(bmName) != bookmarks.end()) {
                return json{{"error", "bookmark already exists: " + bmName}}.dump();
            }
            try {
                double frequency = std::stod(freqStr);
                double bandwidth = std::stod(bwStr);
                int modeId = -1;
                int modeIndex = -1;
                auto radio = getRadioForVfo("");
                if (radio) {
                    updateModeList(radio);
                }
                try {
                    modeId = std::stoi(modeStr);
                    modeIndex = (radio != nullptr && modeId >= 0) ? radio->getDemodIndex(modeId) : -1;
                } catch (...) {
                    if (demodModeListRev.find(modeStr) != demodModeListRev.end()) {
                        modeId = demodModeListRev[modeStr];
                        modeIndex = (radio != nullptr) ? radio->getDemodIndex(modeId) : -1;
                    } else {
                        return json{{"error", "unknown mode: " + modeStr}}.dump();
                    }
                }
                FrequencyBookmark fbm;
                fbm.frequency = frequency;
                fbm.bandwidth = bandwidth;
                fbm.mode = modeId;
                fbm.modeIndex = modeIndex;
                fbm.selected = false;
                fbm.vfoName = gui::waterfall.selectedVFO;
                bookmarks[bmName] = fbm;
                saveByName(selectedListName);
                return json{{"status", "ok"}, {"name", bmName}, {"frequency", frequency}, {"bandwidth", bandwidth}, {"mode_index", modeIndex}, {"mode_id", modeId}}.dump();
            } catch (const std::exception& e) {
                return json{{"error", std::string("parse error: ") + e.what()}}.dump();
            }
        }
        if (cmd == "remove_bookmark") {
            if (args.empty()) {
                return json{{"error", "bookmark name required"}}.dump();
            }
            auto it = bookmarks.find(args);
            if (it == bookmarks.end()) {
                return json{{"error", "bookmark not found: " + args}}.dump();
            }
            bookmarks.erase(it);
            saveByName(selectedListName);
            return json{{"status", "ok"}, {"removed", args}}.dump();
        }
        if (cmd == "apply_bookmark") {
            if (args.empty()) {
                return json{{"error", "bookmark name required"}}.dump();
            }
            auto it = bookmarks.find(args);
            if (it == bookmarks.end()) {
                return json{{"error", "bookmark not found: " + args}}.dump();
            }
            FrequencyBookmark& bm = it->second;
            std::string targetVfo = bm.vfoName.empty() ? gui::waterfall.selectedVFO : bm.vfoName;
            applyBookmark(bm, gui::waterfall.selectedVFO);
            bm.selected = false;
            return json{{"status", "ok"}, {"applied", args}, {"frequency", bm.frequency}, {"bandwidth", bm.bandwidth}, {"vfo", targetVfo.empty() ? "center" : targetVfo}}.dump();
        }
        if (cmd == "get_scanner_status") {
            return json{{"scanning", scanner.isScanning()}, {"current_station", scanner.getCurrentStation()}, {"bookmark_count", (int)bookmarks.size()}}.dump();
        }
        if (cmd == "start_scanner") {
            if (bookmarks.empty()) {
                return json{{"error", "no bookmarks to scan"}}.dump();
            }
            scanner.startScanner();
            return json{{"status", "ok"}, {"scanning", true}}.dump();
        }
        if (cmd == "stop_scanner") {
            scanner.stopScanner();
            return json{{"status", "ok"}, {"scanning", false}}.dump();
        }
        return json{{"error", "unknown command: " + cmd}}.dump();
    }

private:
    bool bookmarkEditDialog() {
        bool open = true;
        gui::mainWindow.lockWaterfallControls = true;

        std::string id = "Edit##freq_manager_edit_popup_" + name;
        ImGui::OpenPopup(id.c_str());

        char nameBuf[1024];
        strcpy(nameBuf, editedBookmarkName.c_str());

        if (ImGui::BeginPopup(id.c_str(), ImGuiWindowFlags_NoResize)) {
            ImGui::BeginTable(("freq_manager_edit_table" + name).c_str(), 2);

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::LeftLabel("Name");
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(200);
            if (ImGui::InputText(("##freq_manager_edit_name" + name).c_str(), nameBuf, 1023)) {
                editedBookmarkName = nameBuf;
            }

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::LeftLabel("Frequency");
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(200);
            ImGui::InputDouble(("##freq_manager_edit_freq" + name).c_str(), &editedBookmark.frequency);

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::LeftLabel("Bandwidth");
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(200);
            ImGui::InputDouble(("##freq_manager_edit_bw" + name).c_str(), &editedBookmark.bandwidth);

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::LeftLabel("Mode");
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(200);

            auto editRadio = getRadioForVfo(editedBookmark.vfoName);
            updateModeList(editRadio);
            if (editRadio != nullptr && editedBookmark.mode >= 0) {
                editedBookmark.modeIndex = editRadio->getDemodIndex(editedBookmark.mode);
            }
            if (ImGui::Combo(("##freq_manager_edit_mode" + name).c_str(), &editedBookmark.modeIndex, demodModeListTxt.c_str())) {
                if (editRadio != nullptr && editedBookmark.modeIndex >= 0 && editedBookmark.modeIndex < (int)editRadio->radioModes.size()) {
                    editedBookmark.mode = editRadio->getDemodByIndex(editedBookmark.modeIndex);
                }
            }

            ImGui::EndTable();

            bool applyDisabled = (strlen(nameBuf) == 0) || (bookmarks.find(editedBookmarkName) != bookmarks.end() && editedBookmarkName != firstEditedBookmarkName);
            if (applyDisabled) { style::beginDisabled(); }
            if (ImGui::Button("Apply")) {
                open = false;

                // If editing, delete the original one
                if (editOpen) {
                    bookmarks.erase(firstEditedBookmarkName);
                }
                bookmarks[editedBookmarkName] = editedBookmark;

                saveByName(selectedListName);
            }
            if (applyDisabled) { style::endDisabled(); }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                open = false;
            }
            ImGui::EndPopup();
        }
        return open;
    }

    bool newListDialog() {
        bool open = true;
        gui::mainWindow.lockWaterfallControls = true;

        float menuWidth = ImGui::GetContentRegionAvail().x;

        std::string id = "New##freq_manager_new_popup_" + name;
        ImGui::OpenPopup(id.c_str());

        char nameBuf[1024];
        strcpy(nameBuf, editedListName.c_str());

        if (ImGui::BeginPopup(id.c_str(), ImGuiWindowFlags_NoResize)) {
            ImGui::LeftLabel("Name");
            ImGui::SetNextItemWidth(menuWidth - ImGui::GetCursorPosX());
            if (ImGui::InputText(("##freq_manager_edit_name" + name).c_str(), nameBuf, 1023)) {
                editedListName = nameBuf;
            }

            bool alreadyExists = (std::find(listNames.begin(), listNames.end(), editedListName) != listNames.end());

            if (strlen(nameBuf) == 0 || alreadyExists) { style::beginDisabled(); }
            if (ImGui::Button("Apply")) {
                open = false;

                config.acquire();
                if (renameListOpen) {
                    config.conf["lists"][editedListName] = config.conf["lists"][firstEditedListName];
                    config.conf["lists"].erase(firstEditedListName);
                }
                else {
                    config.conf["lists"][editedListName]["showOnWaterfall"] = true;
                    config.conf["lists"][editedListName]["bookmarks"] = json::object();
                }
                config.conf["selectedList"] = editedListName;
                refreshWaterfallBookmarks(false);
                config.release(true);
                refreshLists();
                loadByName(editedListName);
            }
            if (strlen(nameBuf) == 0 || alreadyExists) { style::endDisabled(); }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                open = false;
            }
            ImGui::EndPopup();
        }
        return open;
    }

    bool selectListsDialog() {
        gui::mainWindow.lockWaterfallControls = true;

        float menuWidth = ImGui::GetContentRegionAvail().x;

        std::string id = "Select lists##freq_manager_sel_popup_" + name;
        ImGui::OpenPopup(id.c_str());

        bool open = true;

        if (ImGui::BeginPopup(id.c_str(), ImGuiWindowFlags_NoResize)) {
            // No need to lock config since we're not modifying anything and there's only one instance
            for (auto [listName, list] : config.conf["lists"].items()) {
                bool shown = list["showOnWaterfall"];
                if (ImGui::Checkbox((listName + "##freq_manager_sel_list_").c_str(), &shown)) {
                    config.acquire();
                    config.conf["lists"][listName]["showOnWaterfall"] = shown;
                    refreshWaterfallBookmarks(false);
                    config.release(true);
                }
            }

            if (ImGui::Button("Ok")) {
                open = false;
            }
            ImGui::EndPopup();
        }
        return open;
    }

    void refreshLists() {
        listNames.clear();
        listNamesTxt = "";

        config.acquire();
        for (auto [_name, list] : config.conf["lists"].items()) {
            listNames.push_back(_name);
            listNamesTxt += _name;
            listNamesTxt += '\0';
        }
        config.release();
    }

    static RadioModuleInterface* getRadioForVfo(const std::string& vfoName) {
        if (!vfoName.empty()) {
            return (RadioModuleInterface*)core::moduleManager.getInterface(vfoName, "RadioModuleInterface");
        }
        if (!gui::waterfall.selectedVFO.empty()) {
            auto radio = (RadioModuleInterface*)core::moduleManager.getInterface(gui::waterfall.selectedVFO, "RadioModuleInterface");
            if (radio) { return radio; }
        }
        return (RadioModuleInterface*)core::moduleManager.getInterface("", "RadioModuleInterface");
    }

    static int resolveDemodId(const FrequencyBookmark& bm, RadioModuleInterface* radio) {
        if (bm.mode >= 0) {
            return bm.mode;
        }
        if (bm.modeIndex >= 0 && radio != nullptr && bm.modeIndex < (int)radio->radioModes.size()) {
            return radio->getDemodByIndex(bm.modeIndex);
        }
        return -1;
    }

    static std::string getModeName(const FrequencyBookmark& bm, RadioModuleInterface* radio) {
        int demodId = resolveDemodId(bm, radio);
        if (demodId < 0 || radio == nullptr) {
            return "";
        }
        for (const auto& m : radio->radioModes) {
            if (m.second == demodId) {
                return m.first;
            }
        }
        return "";
    }

    void refreshWaterfallBookmarks(bool lockConfig) override {
        if (lockConfig) { config.acquire(); }
        waterfallBookmarks.clear();
        for (auto [listName, list] : config.conf["lists"].items()) {
            if (!((bool)list["showOnWaterfall"])) { continue; }
            WaterfallBookmark wbm;
            wbm.listName = listName;
            for (auto [bookmarkName, bm] : config.conf["lists"][listName]["bookmarks"].items()) {
                wbm.bookmarkName = bookmarkName;
                wbm.bookmark.frequency = config.conf["lists"][listName]["bookmarks"][bookmarkName]["frequency"];
                wbm.bookmark.bandwidth = config.conf["lists"][listName]["bookmarks"][bookmarkName]["bandwidth"];
                int mode = config.conf["lists"][listName]["bookmarks"][bookmarkName].value("mode", -1);
                wbm.bookmark.vfoName = config.conf["lists"][listName]["bookmarks"][bookmarkName].value("vfo", "");
                wbm.bookmark.mode = mode;
                auto radio = getRadioForVfo(wbm.bookmark.vfoName);
                wbm.bookmark.modeIndex = (radio != nullptr && mode >= 0) ? radio->getDemodIndex(mode) : -1;
                wbm.bookmark.selected = false;
                wbm.notValidAfter = 0;
                wbm.extraInfo = "";
                wbm.worked = false;
                waterfallBookmarks.push_back(wbm);
            }
        }
        auto ctm = currentTimeMillis();
        for (auto &tr: transientBookmarks) {
            if (ctm < tr.notValidAfter) {
                waterfallBookmarks.push_back(tr);
            }
        }
        if (lockConfig) { config.release(); }
    }

    void loadFirst() {
        if (listNames.size() > 0) {
            loadByName(listNames[0]);
            return;
        }
        selectedListName = "";
        selectedListId = 0;
    }

    void loadByName(std::string listName) {
        bookmarks.clear();
        if (std::find(listNames.begin(), listNames.end(), listName) == listNames.end()) {
            selectedListName = "";
            selectedListId = 0;
            loadFirst();
            return;
        }
        selectedListId = std::distance(listNames.begin(), std::find(listNames.begin(), listNames.end(), listName));
        selectedListName = listName;
        config.acquire();
        for (auto [bmName, bm] : config.conf["lists"][listName]["bookmarks"].items()) {
            FrequencyBookmark fbm;
            fbm.frequency = bm["frequency"];
            fbm.bandwidth = bm["bandwidth"];
            fbm.mode = bm.value("mode", -1);
            fbm.vfoName = bm.value("vfo", "");
            auto radio = getRadioForVfo(fbm.vfoName);
            fbm.modeIndex = (radio != nullptr && fbm.mode >= 0) ? radio->getDemodIndex(fbm.mode) : -1;
            fbm.selected = false;
            bookmarks[bmName] = fbm;
        }
        config.release();
    }

    void updateModeList(RadioModuleInterface *radio) {
        if (radio == nullptr) {
            if (!cachedRadioModes.empty() || !demodModeList.empty()) {
                cachedRadioModes.clear();
                demodModeList.clear();
                demodModeListRev.clear();
                demodModeListTxt.clear();
            }
            return; // VFO without RadioModuleInterface (e.g. TETRA Demodulator)
        }
        if (radio->radioModes == cachedRadioModes) { return; }
        cachedRadioModes = radio->radioModes;
        demodModeList.clear();
        demodModeListRev.clear();
        demodModeListTxt = "";
        for (auto m : radio->radioModes) {
            demodModeList[m.second] = m.first;
            demodModeListRev[m.first] = m.second;
            demodModeListTxt += m.first;
            demodModeListTxt += std::string("\0", 1);
        }
    }

    void saveByName(std::string listName) {
        config.acquire();
        config.conf["lists"][listName]["bookmarks"] = json::object();
        for (auto [bmName, bm] : bookmarks) {
            config.conf["lists"][listName]["bookmarks"][bmName]["frequency"] = bm.frequency;
            config.conf["lists"][listName]["bookmarks"][bmName]["bandwidth"] = bm.bandwidth;
            int demodId = resolveDemodId(bm, getRadioForVfo(bm.vfoName));
            flog::info("bm.mode={}, bm.modeIndex={}, demodId={}", bm.mode, (int)bm.modeIndex, demodId);
            config.conf["lists"][listName]["bookmarks"][bmName]["mode"] = demodId;
            config.conf["lists"][listName]["bookmarks"][bmName]["vfo"] = bm.vfoName;
        }
        refreshWaterfallBookmarks(false);
        config.release(true);
    }

    static void menuHandler(void* ctx) {
        FrequencyManagerModule* _this = (FrequencyManagerModule*)ctx;

        auto radio = _this->getRadioForVfo("");
        _this->updateModeList(radio);

        float menuWidth = ImGui::GetContentRegionAvail().x;

        // TODO: Replace with something that won't iterate every frame
        std::vector<std::string> selectedNames;
        for (auto& [name, bm] : _this->bookmarks) {
            if (bm.selected) { selectedNames.push_back(name); }
        }

        float lineHeight = ImGui::GetTextLineHeightWithSpacing();

        float btnSize = ImGui::CalcTextSize("Rename").x + 8;
        ImGui::SetNextItemWidth(menuWidth - 24 - (2 * lineHeight) - btnSize);
        if (ImGui::Combo(("##freq_manager_list_sel" + _this->name).c_str(), &_this->selectedListId, _this->listNamesTxt.c_str())) {
            _this->loadByName(_this->listNames[_this->selectedListId]);
            config.acquire();
            config.conf["selectedList"] = _this->selectedListName;
            config.release(true);
        }
        ImGui::SameLine();
        if (_this->listNames.size() == 0) { style::beginDisabled(); }
        if (ImGui::Button(("Rename##_freq_mgr_ren_lst_" + _this->name).c_str(), ImVec2(btnSize, 0))) {
            _this->firstEditedListName = _this->listNames[_this->selectedListId];
            _this->editedListName = _this->firstEditedListName;
            _this->renameListOpen = true;
        }
        if (_this->listNames.size() == 0) { style::endDisabled(); }
        ImGui::SameLine();
        if (ImGui::Button(("+##_freq_mgr_add_lst_" + _this->name).c_str(), ImVec2(lineHeight, 0))) {
            // Find new unique default name
            if (std::find(_this->listNames.begin(), _this->listNames.end(), "New List") == _this->listNames.end()) {
                _this->editedListName = "New List";
            }
            else {
                char buf[64];
                for (int i = 1; i < 1000; i++) {
                    snprintf(buf, sizeof buf, "New List (%d)", i);
                    if (std::find(_this->listNames.begin(), _this->listNames.end(), buf) == _this->listNames.end()) { break; }
                }
                _this->editedListName = buf;
            }
            _this->newListOpen = true;
        }
        ImGui::SameLine();
        if (_this->selectedListName == "") { style::beginDisabled(); }
        if (ImGui::Button(("-##_freq_mgr_del_lst_" + _this->name).c_str(), ImVec2(lineHeight, 0))) {
            _this->deleteListOpen = true;
        }
        if (_this->selectedListName == "") { style::endDisabled(); }

        // Update scanner with current bookmarks
        std::vector<std::string> bookmarkNames;
        for (auto& [name, bm] : _this->bookmarks) {
            bookmarkNames.push_back(name);
        }
        _this->scanner.setBookmarks(bookmarkNames, _this->bookmarks);
        
        // Update and render scanner section
        _this->scanner.update(ImGui::GetIO().DeltaTime);
        _this->scanner.render();

        // List delete confirmation
        if (ImGui::GenericDialog(("freq_manager_del_list_confirm" + _this->name).c_str(), _this->deleteListOpen, GENERIC_DIALOG_BUTTONS_YES_NO, [_this]() {
                ImGui::Text("Deleting list named \"%s\". Are you sure?", _this->selectedListName.c_str());
            }) == GENERIC_DIALOG_BUTTON_YES) {
            config.acquire();
            config.conf["lists"].erase(_this->selectedListName);
            _this->refreshWaterfallBookmarks(false);
            config.release(true);
            _this->refreshLists();
            _this->selectedListId = std::clamp<int>(_this->selectedListId, 0, _this->listNames.size());
            if (_this->listNames.size() > 0) {
                _this->loadByName(_this->listNames[_this->selectedListId]);
            }
            else {
                _this->selectedListName = "";
            }
            config.acquire();
            config.conf["selectedList"] = _this->selectedListName;
            config.release(true);
        }

        if (_this->selectedListName == "") { style::beginDisabled(); }
        //Draw buttons on top of the list
        ImGui::BeginTable(("freq_manager_btn_table" + _this->name).c_str(), 3);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        if (ImGui::Button(("Add##_freq_mgr_add_" + _this->name).c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
            // If there's no VFO selected, just save the center freq


            _this->updateModeList(radio);


            if (gui::waterfall.selectedVFO == "") {
                _this->editedBookmark.frequency = gui::waterfall.getCenterFrequency();
                _this->editedBookmark.bandwidth = 0;
            }
            else {
                _this->editedBookmark.frequency = gui::waterfall.getCenterFrequency() + sigpath::vfoManager.getOffset(gui::waterfall.selectedVFO);
                _this->editedBookmark.bandwidth = sigpath::vfoManager.getBandwidth(gui::waterfall.selectedVFO);
            }
            auto selRadio = (RadioModuleInterface *)core::moduleManager.getInterface(gui::waterfall.selectedVFO, "RadioModuleInterface");
            _this->editedBookmark.mode = (selRadio != nullptr) ? selRadio->getSelectedDemodId() : -1;
            _this->editedBookmark.modeIndex = (selRadio != nullptr && _this->editedBookmark.mode >= 0) ? selRadio->getDemodIndex(_this->editedBookmark.mode) : -1;
            _this->editedBookmark.vfoName = gui::waterfall.selectedVFO;
            _this->editedBookmark.selected = false;


            _this->createOpen = true;

            // Find new unique default name
            if (_this->bookmarks.find("New Bookmark") == _this->bookmarks.end()) {
                _this->editedBookmarkName = "New Bookmark";
            }
            else {
                char buf[64];
                for (int i = 1; i < 1000; i++) {
                    snprintf(buf, sizeof buf, "New Bookmark (%d)", i);
                    if (_this->bookmarks.find(buf) == _this->bookmarks.end()) { break; }
                }
                _this->editedBookmarkName = buf;
            }
        }

        ImGui::TableSetColumnIndex(1);
        if (selectedNames.size() == 0 && _this->selectedListName != "") { style::beginDisabled(); }
        if (ImGui::Button(("Remove##_freq_mgr_rem_" + _this->name).c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
            _this->deleteBookmarksOpen = true;
        }
        if (selectedNames.size() == 0 && _this->selectedListName != "") { style::endDisabled(); }
        ImGui::TableSetColumnIndex(2);
        if (selectedNames.size() != 1 && _this->selectedListName != "") { style::beginDisabled(); }
        if (ImGui::Button(("Edit##_freq_mgr_edt_" + _this->name).c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0))) {
            _this->editOpen = true;
            _this->editedBookmark = _this->bookmarks[selectedNames[0]];
            auto editRadio = _this->getRadioForVfo(_this->editedBookmark.vfoName);
            _this->updateModeList(editRadio);
            if (editRadio != nullptr && _this->editedBookmark.mode >= 0) {
                _this->editedBookmark.modeIndex = editRadio->getDemodIndex(_this->editedBookmark.mode);
            } else if (editRadio == nullptr) {
                _this->editedBookmark.modeIndex = -1;
            }
            _this->editedBookmarkName = selectedNames[0];
            _this->firstEditedBookmarkName = selectedNames[0];
        }
        if (selectedNames.size() != 1 && _this->selectedListName != "") { style::endDisabled(); }

        ImGui::EndTable();

        // Bookmark delete confirm dialog
        // List delete confirmation
        if (ImGui::GenericDialog(("freq_manager_del_list_confirm" + _this->name).c_str(), _this->deleteBookmarksOpen, GENERIC_DIALOG_BUTTONS_YES_NO, [_this]() {
                ImGui::TextUnformatted("Deleting selected bookmaks. Are you sure?");
            }) == GENERIC_DIALOG_BUTTON_YES) {
            for (auto& _name : selectedNames) { _this->bookmarks.erase(_name); }
            _this->saveByName(_this->selectedListName);
        }

        // Bookmark list
        if (ImGui::BeginTable(("freq_manager_bkm_table" + _this->name).c_str(), 2, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 200.0f * style::uiScale))) {
            ImGui::TableSetupColumn("Name");
            ImGui::TableSetupColumn("Bookmark");
            ImGui::TableSetupScrollFreeze(2, 1);
            ImGui::TableHeadersRow();
            for (auto& [name, bm] : _this->bookmarks) {
                bool vfoMissing = !bm.vfoName.empty() && !sigpath::vfoManager.vfoExists(bm.vfoName);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImVec2 min = ImGui::GetCursorPos();

                if (vfoMissing) { style::beginDisabled(); }
                if (ImGui::Selectable((name + "##_freq_mgr_bkm_name_" + _this->name).c_str(), &bm.selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_SelectOnClick)) {
                    // if shift or control isn't pressed, deselect all others
                    if (!ImGui::GetIO().KeyShift && !ImGui::GetIO().KeyCtrl) {
                        for (auto& [_name, _bm] : _this->bookmarks) {
                            if (name == _name) { continue; }
                            _bm.selected = false;
                        }
                    }
                }
                if (vfoMissing) {
                    style::endDisabled();
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Radio \"%s\" is not available", bm.vfoName.c_str());
                    }
                }
                if (ImGui::TableGetHoveredColumn() >= 0 && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    applyBookmark(bm, gui::waterfall.selectedVFO);
                }

                ImGui::TableSetColumnIndex(1);
                if (vfoMissing) {
                    ImGui::Text("%s ", utils::formatFreq(bm.frequency).c_str());
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "X");
                } else {
                    auto bmRadio = _this->getRadioForVfo(bm.vfoName);
                    ImGui::Text("%s %s", utils::formatFreq(bm.frequency).c_str(), _this->getModeName(bm, bmRadio).c_str());
                }
//		std::string modeStr = (radio != nullptr && bm.modeIndex >= 0) ? demodModeList[radio->getDemodByIndex(bm.modeIndex)] : "DIGITAL";
//		ImGui::Text("%s %s", utils::formatFreq(bm.frequency).c_str(), modeStr.c_str());

                ImVec2 max = ImGui::GetCursorPos();
            }
            ImGui::EndTable();
        }


        if (selectedNames.size() != 1 && _this->selectedListName != "") { style::beginDisabled(); }
        if (ImGui::Button(("Apply##_freq_mgr_apply_" + _this->name).c_str(), ImVec2(menuWidth, 0))) {
            FrequencyBookmark& bm = _this->bookmarks[selectedNames[0]];
            applyBookmark(bm, gui::waterfall.selectedVFO);
            bm.selected = false;
        }
        if (selectedNames.size() != 1 && _this->selectedListName != "") { style::endDisabled(); }

        //Draw import and export buttons
        ImGui::BeginTable(("freq_manager_bottom_btn_table" + _this->name).c_str(), 2);
        ImGui::TableNextRow();

        ImGui::TableSetColumnIndex(0);
        if (ImGui::Button(("Import##_freq_mgr_imp_" + _this->name).c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0)) && !_this->importOpen) {
            _this->importOpen = true;
            _this->importDialog = new pfd::open_file("Import bookmarks", "", { "JSON Files (*.json)", "*.json", "All Files", "*" }, pfd::opt::multiselect);
        }

        ImGui::TableSetColumnIndex(1);
        if (selectedNames.size() == 0 && _this->selectedListName != "") { style::beginDisabled(); }
        if (ImGui::Button(("Export##_freq_mgr_exp_" + _this->name).c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0)) && !_this->exportOpen) {
            _this->exportedBookmarks = json::object();
            config.acquire();
            for (auto& _name : selectedNames) {
                _this->exportedBookmarks["bookmarks"][_name] = config.conf["lists"][_this->selectedListName]["bookmarks"][_name];
            }
            config.release();
            _this->exportOpen = true;
            _this->exportDialog = new pfd::save_file("Export bookmarks", "", { "JSON Files (*.json)", "*.json", "All Files", "*" });
        }
        if (selectedNames.size() == 0 && _this->selectedListName != "") { style::endDisabled(); }
        ImGui::EndTable();

        if (ImGui::Button(("Select displayed lists##_freq_mgr_exp_" + _this->name).c_str(), ImVec2(menuWidth, 0))) {
            _this->selectListsOpen = true;
        }

        ImGui::LeftLabel("Bookmark display mode");
        ImGui::SetNextItemWidth(menuWidth - ImGui::GetCursorPosX());
        if (ImGui::Combo(("##_freq_mgr_dms_" + _this->name).c_str(), &_this->bookmarkDisplayMode, bookmarkDisplayModesTxt)) {
            config.acquire();
            config.conf["bookmarkDisplayMode"] = _this->bookmarkDisplayMode;
            config.release(true);
        }

        if (_this->selectedListName == "") { style::endDisabled(); }

        if (_this->createOpen) {
            _this->createOpen = _this->bookmarkEditDialog();
        }

        if (_this->editOpen) {
            _this->editOpen = _this->bookmarkEditDialog();
        }

        if (_this->newListOpen) {
            _this->newListOpen = _this->newListDialog();
        }

        if (_this->renameListOpen) {
            _this->renameListOpen = _this->newListDialog();
        }

        if (_this->selectListsOpen) {
            _this->selectListsOpen = _this->selectListsDialog();
        }

        // Handle import and export
        if (_this->importOpen && _this->importDialog->ready()) {
            _this->importOpen = false;
            std::vector<std::string> paths = _this->importDialog->result();
            if (paths.size() > 0 && _this->listNames.size() > 0) {
                _this->importBookmarks(paths[0]);
            }
            delete _this->importDialog;
        }
        if (_this->exportOpen && _this->exportDialog->ready()) {
            _this->exportOpen = false;
            std::string path = _this->exportDialog->result();
            if (path != "") {
                _this->exportBookmarks(path);
            }
            delete _this->exportDialog;
        }
    }

    struct Drawn {
        ImRect rect;
        int index;
    };

    std::vector<Drawn> rects;

    static void fftRedraw(ImGui::WaterFall::FFTRedrawArgs args, void* ctx) {

        FrequencyManagerModule* _this = (FrequencyManagerModule*)ctx;

        _this->rects.clear();

        if (_this->bookmarkDisplayMode == BOOKMARK_DISP_MODE_OFF) { return; }


        int index = -1;
        auto ctm = currentTimeMillis();
        for (auto const &bm : _this->waterfallBookmarks) {
            index++;

            if (bm.notValidAfter && ctm > bm.notValidAfter) { continue; }

            bool vfoMissing = !bm.bookmark.vfoName.empty() && !sigpath::vfoManager.vfoExists(bm.bookmark.vfoName);

            double centerXpos = args.min.x + std::round((bm.bookmark.frequency - args.lowFreq) * args.freqToPixelRatio);

            ImVec2 nameSize = ImGui::CalcTextSize(bm.bookmarkName.c_str());
            ImVec2 rectMin, rectMax;
            float layoutOverlapStep = nameSize.y + 1;
            if (_this->bookmarkDisplayMode == BOOKMARK_DISP_MODE_TOP) {
                rectMin = ImVec2(centerXpos - (nameSize.x / 2) - 5, args.min.y);
                rectMax = ImVec2(centerXpos + (nameSize.x / 2) + 5, rectMin.y + nameSize.y);
            } else {
                rectMax = ImVec2(centerXpos + (nameSize.x / 2) + 5, args.max.y);
                rectMin = ImVec2(centerXpos - (nameSize.x / 2) - 5, rectMax.y - nameSize.y);
                layoutOverlapStep = -layoutOverlapStep;
            }

            ImVec2 clampedRectMin = ImVec2(std::clamp<double>(rectMin.x, args.min.x, args.max.x), rectMin.y);
            ImVec2 clampedRectMax = ImVec2(std::clamp<double>(rectMax.x, args.min.x, args.max.x), rectMax.y);

            if (clampedRectMax.x - clampedRectMin.x > 0) {
                auto newRect = ImRect{clampedRectMin, clampedRectMax};
again:
                for (const auto &existing: _this->rects) {
                    if (existing.rect.Overlaps(newRect)) {
                        newRect.Min.y += layoutOverlapStep;
                        newRect.Max.y += layoutOverlapStep;
                        goto again;
                    }
                }
                clampedRectMax = newRect.Max;
                clampedRectMin = newRect.Min;
                rectMin.y = clampedRectMin.y;
                rectMax.y = clampedRectMax.y;
                if (clampedRectMin.y < args.min.y || clampedRectMax.y > args.max.y) {
                    continue; // dont draw at all.
                }
                args.window->DrawList->AddRectFilled(clampedRectMin, clampedRectMax, bm.worked ? IM_COL32(0, 255, 0, 255) : (vfoMissing ? IM_COL32(255, 80, 80, 255) : IM_COL32(255, 255, 0, 255)));
                _this->rects.emplace_back(Drawn { newRect, index } );
            }
            if (rectMin.x >= args.min.x && rectMax.x <= args.max.x) {
                if (vfoMissing) {
                    // Red cross over the label: the radio this bookmark belongs to is gone
                    ImVec2 crossCenter = ImVec2(centerXpos, rectMin.y + (nameSize.y / 2.0f));
                    float crossHalf = nameSize.y * 0.35f;
                    args.window->DrawList->AddLine(ImVec2(crossCenter.x - crossHalf, crossCenter.y - crossHalf), ImVec2(crossCenter.x + crossHalf, crossCenter.y + crossHalf), IM_COL32(255, 0, 0, 255), 2.0f);
                    args.window->DrawList->AddLine(ImVec2(crossCenter.x - crossHalf, crossCenter.y + crossHalf), ImVec2(crossCenter.x + crossHalf, crossCenter.y - crossHalf), IM_COL32(255, 0, 0, 255), 2.0f);
                } else {
                    args.window->DrawList->AddText(ImVec2(centerXpos - (nameSize.x / 2), rectMin.y), IM_COL32(0, 0, 0, 255), bm.bookmarkName.c_str());
                }
            }
            if (bm.bookmark.frequency >= args.lowFreq && bm.bookmark.frequency <= args.highFreq) {
                args.window->DrawList->AddLine(ImVec2(centerXpos, args.min.y), ImVec2(centerXpos, args.max.y), bm.worked ? IM_COL32(0, 255, 0, 255) : IM_COL32(255, 255, 0, 255));
            }

        }
    }

    bool mouseAlreadyDown = false;
    bool mouseClickedInLabel = false;
    static void fftInput(ImGui::WaterFall::InputHandlerArgs args, void* ctx) {
        FrequencyManagerModule* _this = (FrequencyManagerModule*)ctx;
        if (_this->bookmarkDisplayMode == BOOKMARK_DISP_MODE_OFF) { return; }

        if (_this->mouseClickedInLabel) {
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                _this->mouseClickedInLabel = false;
            }
            gui::waterfall.inputHandled = true;
            return;
        }

        // First check that the mouse clicked outside of any label. Also get the bookmark that's hovered
        bool inALabel = false;
        WaterfallBookmark hoveredBookmark;
        std::string hoveredBookmarkName;

        for(auto &d: _this->rects) {
            if (ImGui::IsMouseHoveringRect(d.rect.Min, d.rect.Max)) {
                inALabel = true;
                hoveredBookmark = _this->waterfallBookmarks[d.index];
                hoveredBookmarkName = hoveredBookmark.bookmarkName;
                break;
            }
        }

        // Check if mouse was already down
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !inALabel) {
            _this->mouseAlreadyDown = true;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            _this->mouseAlreadyDown = false;
            _this->mouseClickedInLabel = false;
        }

        // If yes, cancel
        if (_this->mouseAlreadyDown || !inALabel) { return; }

        gui::waterfall.inputHandled = true;
        auto radio = _this->getRadioForVfo(hoveredBookmark.bookmark.vfoName);
        _this->updateModeList(radio);

        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            _this->mouseClickedInLabel = true;
            applyBookmark(hoveredBookmark.bookmark, gui::waterfall.selectedVFO);
        }

        ImGui::BeginTooltip();
        ImGui::TextUnformatted(hoveredBookmarkName.c_str());
        ImGui::Separator();
        ImGui::Text("List: %s", hoveredBookmark.listName.c_str());
        ImGui::Text("Frequency: %s", utils::formatFreq(hoveredBookmark.bookmark.frequency).c_str());
        ImGui::Text("Bandwidth: %s", utils::formatFreq(hoveredBookmark.bookmark.bandwidth).c_str());
        if (!hoveredBookmark.bookmark.vfoName.empty() && !sigpath::vfoManager.vfoExists(hoveredBookmark.bookmark.vfoName)) {
            ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "Radio \"%s\" is not available", hoveredBookmark.bookmark.vfoName.c_str());
        } else {
            ImGui::Text("Mode: %s", _this->getModeName(hoveredBookmark.bookmark, radio).c_str());
        }
        ImGui::EndTooltip();
    }

    json exportedBookmarks;
    bool importOpen = false;
    bool exportOpen = false;
    pfd::open_file* importDialog;
    pfd::save_file* exportDialog;

    void importBookmarks(std::string path) {
        std::ifstream fs(wstr::str2wstr(path));
        json importBookmarks;
        fs >> importBookmarks;

        if (!importBookmarks.contains("bookmarks")) {
            flog::error("File does not contains any bookmarks");
            return;
        }

        if (!importBookmarks["bookmarks"].is_object()) {
            flog::error("Bookmark attribute is invalid");
            return;
        }

        // Load every bookmark
        for (auto const [_name, bm] : importBookmarks["bookmarks"].items()) {
            if (bookmarks.find(_name) != bookmarks.end()) {
                flog::warn("Bookmark with the name '{0}' already exists in list, skipping", _name);
                continue;
            }
            FrequencyBookmark fbm;
            fbm.frequency = bm["frequency"];
            fbm.bandwidth = bm["bandwidth"];
            fbm.mode = bm.value("mode", -1);
            fbm.vfoName = bm.value("vfo", "");
            auto bmRadio = getRadioForVfo(fbm.vfoName);
            fbm.modeIndex = (bmRadio != nullptr && fbm.mode >= 0) ? bmRadio->getDemodIndex(fbm.mode) : -1;
            fbm.selected = false;
            bookmarks[_name] = fbm;
        }
        saveByName(selectedListName);

        fs.close();
    }

    void exportBookmarks(std::string path) {
        std::ofstream fs(wstr::str2wstr(path));
        fs << exportedBookmarks;
        fs.close();
    }

    std::string name;
    bool enabled = true;
    bool createOpen = false;
    bool editOpen = false;
    bool newListOpen = false;
    bool renameListOpen = false;
    bool selectListsOpen = false;

    bool deleteListOpen = false;
    bool deleteBookmarksOpen = false;

    EventHandler<ImGui::WaterFall::FFTRedrawArgs> fftRedrawHandler;
    EventHandler<ImGui::WaterFall::InputHandlerArgs> inputHandler;

    std::map<std::string, FrequencyBookmark> bookmarks;

    std::string editedBookmarkName = "";
    std::string firstEditedBookmarkName = "";
    FrequencyBookmark editedBookmark;

    std::vector<std::string> listNames;
    std::string listNamesTxt = "";
    std::string selectedListName = "";
    int selectedListId = 0;

    std::string editedListName;
    std::string firstEditedListName;

    std::vector<WaterfallBookmark> waterfallBookmarks;
    std::vector<std::pair<std::string, int>> cachedRadioModes;
    Scanner scanner{this};

    int bookmarkDisplayMode = 0;
};

void applyBookmark(FrequencyBookmark bm, std::string vfoName) {
    // A bookmark may remember the radio/VFO it was saved for. If it does, apply
    // to that radio instead of whatever VFO is currently selected.
    std::string targetVfo = bm.vfoName.empty() ? vfoName : bm.vfoName;
    if (targetVfo == "") {
        // TODO: Replace with proper tune call
        gui::waterfall.setCenterFrequency(bm.frequency);
        gui::waterfall.centerFreqMoved = true;
        return;
    }
    // Radio no longer exists (module not loaded): bookmark is disabled, do nothing
    if (!sigpath::vfoManager.vfoExists(targetVfo)) { return; }
    for(auto x: core::moduleManager.instances) {
        ModuleManager::Instance *pInstance = x.second.instance;
        auto radio = (RadioModuleInterface *)pInstance->getInterface("RadioModuleInterface");
        if (radio && x.first == targetVfo) {
            int mode = (bm.mode >= 0) ? bm.mode : ((bm.modeIndex >= 0 && bm.modeIndex < (int)radio->radioModes.size()) ? (int)radio->getDemodByIndex(bm.modeIndex) : -1);
            float bandwidth = bm.bandwidth;
            if (mode >= 0) {
                core::modComManager.callInterface(targetVfo, RADIO_IFACE_CMD_SET_MODE, &mode, NULL);
            }
            core::modComManager.callInterface(targetVfo, RADIO_IFACE_CMD_SET_BANDWIDTH, &bandwidth, NULL);
        }
    }
    tuner::tune(tuner::TUNER_MODE_NORMAL, targetVfo, bm.frequency);
}



MOD_EXPORT void _INIT_() {
    json def = json({});
    def["selectedList"] = "General";
    def["bookmarkDisplayMode"] = BOOKMARK_DISP_MODE_TOP;
    def["lists"]["General"]["showOnWaterfall"] = true;
    def["lists"]["General"]["bookmarks"] = json::object();
    
    // Scanner defaults
    def["scanner"] = json::object();
    def["scanner"]["scanIntervalMs"] = 100.0f;
    def["scanner"]["listenTimeSec"] = 10.0f;
    def["scanner"]["noiseFloor"] = -120.0f;
    def["scanner"]["signalMarginDb"] = 6.0f;
    def["scanner"]["squelchEnabled"] = false;

    config.setPath(std::string(core::getRoot()) + "/frequency_manager_config.json");
    config.load(def);
    config.enableAutoSave();

    // Check if of list and convert if they're the old type
    config.acquire();
    if (!config.conf.contains("bookmarkDisplayMode")) {
        config.conf["bookmarkDisplayMode"] = BOOKMARK_DISP_MODE_TOP;
    }
    for (auto [listName, list] : config.conf["lists"].items()) {
        if (list.contains("bookmarks") && list.contains("showOnWaterfall") && list["showOnWaterfall"].is_boolean()) { continue; }
        json newList;
        newList = json::object();
        newList["showOnWaterfall"] = true;
        newList["bookmarks"] = list;
        config.conf["lists"][listName] = newList;
    }
    config.release(true);
}

MOD_EXPORT ModuleManager::Instance* _CREATE_INSTANCE_(std::string name) {
    return new FrequencyManagerModule(name);
}

MOD_EXPORT void _DELETE_INSTANCE_(void* instance) {
    delete (FrequencyManagerModule*)instance;
}

MOD_EXPORT void _END_() {
    config.disableAutoSave();
    config.save();
}
