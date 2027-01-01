#include "language.h"
#include "settings/settings.h"

// Respect existing preferences before matching the Windows display language.
void loadLanguage(void) {
    WCHAR code[LOCALE_NAME_MAX_LENGTH] = L"";
    DWORD size = sizeof(code);
    LANGID systemLanguage = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"Language", RRF_RT_REG_SZ, NULL, code, &size) != ERROR_SUCCESS) {
        DWORD english;
        size = sizeof(english);
        if (RegGetValueW(HKEY_CURRENT_USER, settingsKey, L"English", RRF_RT_REG_DWORD,
                         NULL, &english, &size) == ERROR_SUCCESS)
            lstrcpyW(code, english ? L"en" : L"zh-Hans");
        else
            systemLanguage = GetUserDefaultUILanguage();
    }
    tcLanguage = TC_ENGLISH;
    for (int i = 0; i < TC_LANGUAGE_COUNT; ++i) {
        const WCHAR *tag = tcStrings[i][TC_TEXT_LANGUAGE_CODE];
        BOOL match = systemLanguage ? PRIMARYLANGID(LocaleNameToLCID(tag, 0)) == PRIMARYLANGID(systemLanguage)
                                    : !lstrcmpiW(code, tag);
        if (match) {
            tcLanguage = i;
            break;
        }
    }
}

// Store the language tag so adding or reordering catalogs keeps the same selection.
BOOL saveLanguage(int index) {
    const WCHAR *code = tcStrings[index][TC_TEXT_LANGUAGE_CODE];
    return RegSetKeyValueW(HKEY_CURRENT_USER, settingsKey, L"Language", REG_SZ,
                           code, (lstrlenW(code) + 1) * sizeof(WCHAR)) == ERROR_SUCCESS;
}
