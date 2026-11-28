// Original whole-map terrain dialogs on the owned Terrain frame.
struct TerrainFieldTask {
    Block* block;
    HWND terrain;
    ULONGLONG deadline;
    const wchar_t* dialogTitle;
    bool cliffs = false, retain = false, random = false;
    int strength = 50, variability = 50;
    std::wstring value;
    HWND dialog = nullptr;
    HANDLE confirmationThread = nullptr;
    std::atomic<HWND> confirmedWarning{nullptr};
    std::atomic<bool> stopConfirmation{false};
    bool failed = false;
};
static thread_local TerrainFieldTask* terrainFieldTask;

static bool HeightCheckbox(HWND dialog, int id, const wchar_t* label, bool checked) {
    auto control = Control(dialog, L"Button", id);
    if (!control || !IsWindowEnabled(control) || Clean(Text(control)) != label) return false;
    SendMessageW(control, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), reinterpret_cast<LPARAM>(control));
    return SendMessageW(control, BM_GETCHECK, 0, 0) == (checked ? BST_CHECKED : BST_UNCHECKED);
}

static bool HeightSlider(HWND dialog, int id, int value) {
    auto control = Control(dialog, L"msctls_trackbar32", id);
    if (!control || !IsWindowEnabled(control) || SendMessageW(control, TBM_GETRANGEMIN, 0, 0) != 0 ||
        SendMessageW(control, TBM_GETRANGEMAX, 0, 0) != 100) return false;
    SendMessageW(control, TBM_SETPOS, TRUE, value);
    SendMessageW(dialog, WM_HSCROLL, MAKEWPARAM(TB_ENDTRACK, 0), reinterpret_cast<LPARAM>(control));
    return SendMessageW(control, TBM_GETPOS, 0, 0) == value;
}

static bool TerrainFieldNumber(HWND dialog, const std::wstring& request) {
    auto control = Control(dialog, L"Edit", 14);
    if (!control || !IsWindowEnabled(control)) return false;
    if (request != L"-") {
        if (!SetWindowTextW(control, request.c_str())) return false;
        SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(14, EN_CHANGE), reinterpret_cast<LPARAM>(control));
        SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(14, EN_KILLFOCUS), reinterpret_cast<LPARAM>(control));
    }
    auto actual = Text(control);
    wchar_t* end = nullptr;
    const double actualValue = wcstod(actual.c_str(), &end);
    if (end == actual.c_str() || *end || !std::isfinite(actualValue)) return false;
    return request == L"-" || actualValue == wcstod(request.c_str(), nullptr);
}

static std::wstring TerrainFieldText(HWND window) {
    wchar_t buffer[256]{};
    DWORD_PTR copied = 0;
    if (!SendMessageTimeoutW(window, WM_GETTEXT, _countof(buffer), reinterpret_cast<LPARAM>(buffer),
            SMTO_BLOCK | SMTO_ABORTIFHUNG, 100, &copied)) return {};
    return {buffer, static_cast<size_t>(copied)};
}

// The nested standard Warning dialog need not dispatch thread timers. Its
// observer only reads and posts to the exact original controls on this UI thread.
static DWORD WINAPI ConfirmTerrainField(LPVOID argument) {
    auto& task = *static_cast<TerrainFieldTask*>(argument);
    const DWORD thread = GetWindowThreadProcessId(task.terrain, nullptr);
    while (!task.stopConfirmation.load() && GetTickCount64() < task.deadline) {
        std::vector<HWND> roots;
        EnumThreadWindows(thread, EnumRoots, reinterpret_cast<LPARAM>(&roots));
        HWND warning = nullptr;
        bool ambiguous = false;
        for (HWND window : roots) {
            if (!IsWindowVisible(window) || !IsWindowEnabled(window) || Class(window) != L"#32770" ||
                TerrainFieldText(window) != L"Warning") continue;
            if (warning) { ambiguous = true; break; }
            warning = window;
        }
        if (!ambiguous && warning && !IsWindowEnabled(task.dialog) && !IsWindowEnabled(task.terrain)) {
            bool matchingText = false;
            for (HWND child : Children(warning)) {
                if (Class(child) == L"Static" && TerrainFieldText(child) ==
                        L"This operation cannot be undone, and all existing undo information will be cleared.  Continue?")
                    matchingText = true;
            }
            const HWND yes = Control(warning, L"Button", IDYES);
            if (!task.stopConfirmation.load() && matchingText && yes && IsWindowEnabled(yes) &&
                Clean(TerrainFieldText(yes)) == L"Yes" &&
                PostMessageW(warning, WM_COMMAND, MAKEWPARAM(IDYES, BN_CLICKED), reinterpret_cast<LPARAM>(yes))) {
                task.confirmedWarning.store(warning);
                return 0;
            }
        }
        Sleep(25);
    }
    return 0;
}

static void AbortTerrainField(TerrainFieldTask& task, uint32_t code, const wchar_t* reason) {
    if (task.failed) return;
    task.failed = true;
    Fail(task.block, code, reason);
    task.stopConfirmation.store(true);
    if (task.dialog && IsWindowVisible(task.dialog)) {
        if (auto cancel = Control(task.dialog, L"Button", 12); cancel && Clean(Text(cancel)) == L"Cancel")
            PostMessageW(task.dialog, WM_COMMAND, 12, reinterpret_cast<LPARAM>(cancel));
    }
}

static void CALLBACK TerrainFieldTimer(HWND, UINT, UINT_PTR, DWORD) {
    auto task = terrainFieldTask;
    if (!task || task->failed || task->confirmationThread) return;
    if (GetTickCount64() > task->deadline) {
        AbortTerrainField(*task, 164, L"Original terrain field dialog did not complete");
        return;
    }
    auto dialog = ExactRoot(task->dialogTitle);
    if (!dialog || !IsWindowEnabled(dialog)) return;
    task->dialog = dialog;
    auto ok = Control(dialog, L"Button", 11);
    if (!ok || Clean(Text(ok)) != L"OK" || !IsWindowEnabled(ok)) {
        AbortTerrainField(*task, 165, L"Original terrain field OK control is unavailable");
        return;
    }
    const bool accepted = task->cliffs ? TerrainFieldNumber(dialog, task->value) :
        HeightCheckbox(dialog, 13, L"Retain Existing Heights", task->retain) &&
        TerrainFieldNumber(dialog, task->value) &&
        HeightCheckbox(dialog, 16, L"Add Random Height", task->random) &&
        (!task->random || (HeightSlider(dialog, 17, task->strength) &&
                           HeightSlider(dialog, 18, task->variability)));
    if (!accepted) {
        AbortTerrainField(*task, 165, L"Original terrain field controls did not accept the exact parameters");
        return;
    }
    task->confirmationThread = CreateThread(nullptr, 0, ConfirmTerrainField, task, 0, nullptr);
    if (!task->confirmationThread || !PostMessageW(dialog, WM_COMMAND, MAKEWPARAM(11, BN_CLICKED),
            reinterpret_cast<LPARAM>(ok))) {
        AbortTerrainField(*task, 166, L"Native terrain field confirmation could not be started");
        return;
    }
    ++task->block->commandsDispatched;
}

static void RunTerrainFieldDialog(Block* b, HWND terrain) {
    const bool cliffs = b->operation == TerrainAdjustCliffLevel;
    const auto titleLabel = cliffs ? L"Adjust Cliff Level" : L"Modify Height Field";
    TerrainFieldTask task{b, terrain, GetTickCount64() + 45000, titleLabel, cliffs};
    std::filesystem::path options(b->mapPath);
    std::error_code ec;
    const auto size = std::filesystem::file_size(options, ec);
    if (!options.is_absolute() || options.filename() != (cliffs ? L"CliffLevelOptions.txt" : L"HeightFieldOptions.txt") || ec || size > 128) {
        Fail(b, 163, L"Private terrain field options are missing or invalid"); return;
    }
    std::wifstream input(options);
    input.imbue(std::locale::classic());
    std::wstring version, extra;
    if (cliffs) {
        int delta = 0;
        if (!(input >> version >> delta) || input >> extra || version != L"cliff-level-v1" ||
            delta < -15 || delta > 15) {
            Fail(b, 163, L"Private cliff adjustment failed validation"); return;
        }
        task.value = std::to_wstring(delta);
    } else {
        int retain = 0, random = 0;
        if (!(input >> version >> retain >> task.value >> random >> task.strength >> task.variability) ||
            input >> extra || version != L"height-field-v1" ||
            (retain != 0 && retain != 1) || (random != 0 && random != 1) ||
            task.strength < 0 || task.strength > 100 || task.variability < 0 || task.variability > 100) {
            Fail(b, 163, L"Private height field options failed validation"); return;
        }
        task.retain = retain != 0;
        task.random = random != 0;
        if (task.value != L"-") {
            wchar_t* end = nullptr;
            double value = wcstod(task.value.c_str(), &end);
            if (end == task.value.c_str() || *end || !std::isfinite(value)) {
                Fail(b, 163, L"Base height must be finite"); return;
            }
        }
    }
    const auto command = FindCommand(terrain, {L"Data"}, {cliffs ? L"Adjust Cliff Level" : L"Modify Height Field..."});
    if (!command || ExactRoot(titleLabel) || ExactRoot(L"Warning") ||
        !DocumentWindow(Text(terrain), b->expectedDocument, nullptr, false)) {
        Fail(b, 167, L"Original terrain field command requires a clean private map"); return;
    }
    HMODULE pinned = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&TerrainFieldTimer), &pinned)) {
        Fail(b, 168, L"Cannot retain the terrain field callback"); return;
    }
    terrainFieldTask = &task;
    const auto timer = SetTimer(nullptr, 0, 75, TerrainFieldTimer);
    if (!timer) {
        terrainFieldTask = nullptr;
        Fail(b, 168, L"Cannot start the terrain field callback"); return;
    }
    ++b->commandsDispatched;
    SendMessageW(terrain, WM_COMMAND, command, 0);
    // The original host can return from WM_COMMAND before its modal chain
    // finishes. Keep dispatching until the exact dialog and warning are gone.
    while (!task.failed && GetTickCount64() < task.deadline) {
        const auto warning = task.confirmedWarning.load();
        if (warning && !IsWindowVisible(warning) && !IsWindowVisible(task.dialog) &&
            IsWindowEnabled(terrain)) break;
        MSG message{};
        for (int count = 0; count < 100 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++count) {
            if (message.message == WM_QUIT) {
                PostQuitMessage(static_cast<int>(message.wParam));
                AbortTerrainField(task, 169, L"Editor exited during the original terrain field command");
                break;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 25, QS_ALLINPUT);
    }
    KillTimer(nullptr, timer);
    terrainFieldTask = nullptr;
    task.stopConfirmation.store(true);
    if (task.confirmationThread) {
        WaitForSingleObject(task.confirmationThread, INFINITE);
        CloseHandle(task.confirmationThread);
    }
    const auto warning = task.confirmedWarning.load();
    const auto title = Text(terrain);
    if (task.failed) return;
    Log(b, L"terrain field readback warning=%p warningVisible=%d dialogVisible=%d enabled=%d title=%s\n",
        warning, IsWindowVisible(warning), IsWindowVisible(task.dialog), IsWindowEnabled(terrain), title.c_str());
    if (!warning || IsWindowVisible(warning) || IsWindowVisible(task.dialog) || !IsWindowEnabled(terrain) ||
        !DocumentWindow(title, b->expectedDocument, nullptr, true)) {
        Fail(b, 169, L"Original terrain field command did not finish on the private map"); return;
    }
    ++b->commandsDispatched;
    b->generatorCommand = command;
    wcsncpy_s(b->loadedTitle, title.c_str(), _TRUNCATE);
    Log(b, L"terrain field command completed: dialog=%s value=%s retain=%d random=%d strength=%d variability=%d\n",
        titleLabel, task.value.c_str(), task.retain, task.random, task.strength, task.variability);
}
