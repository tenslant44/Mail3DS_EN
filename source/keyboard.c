// keyboard.c - Custom soft keyboard (supports Chinese pinyin input)
#include "keyboard.h"
#include "ui.h"
#include "ime_pinyin.h"
#include <stdio.h>
#include <string.h>

// ========== Pinyin IME globals ==========
static PinyinIme* s_pinyin = NULL;
static int s_candidateIndex = 0;  // Currently selected candidate index
static int s_candidatePage = 0;   // Candidate paging
static bool s_multiline = false;  // Multiline mode

// ========== Keyboard layout constants ==========
// Y offset in multiline mode
#define KB_MULTI_OFFSET  24
// Candidate bar
#define KB_CAND_Y       0
#define KB_CAND_H       32
// Input display area
#define KB_INPUT_Y      35
#define KB_INPUT_H      28
#define KB_INPUT_H_MULTI 52  // Input area height in multiline mode
// Three rows of letter keys
#define KB_KEY_W        29
#define KB_KEY_H        30
#define KB_KEY_STEP     31
#define KB_ROW1_Y       68
#define KB_ROW2_Y       102
#define KB_ROW3_Y       136
// Delete key
#define KB_DEL_X        270
#define KB_DEL_W        46
// Bottom function keys
#define KB_ACTION_Y     172
#define KB_ACTION_H     35
#define KB_BTN_LANG_X   5
#define KB_BTN_LANG_W   47
#define KB_BTN_SYM_X    56
#define KB_BTN_SYM_W    47
#define KB_BTN_SPACE_X  107
#define KB_BTN_SPACE_W  69
#define KB_BTN_CANCEL_X 180
#define KB_BTN_CANCEL_W 56
#define KB_BTN_OK_X     240
#define KB_BTN_OK_W     75

// Dynamically get the Y coordinate (shifted down in multiline mode)
static inline int KB_Y(int baseY)
{
    return s_multiline ? baseY + KB_MULTI_OFFSET : baseY;
}
static inline int KB_INPUT_H_ACTUAL(void)
{
    return s_multiline ? KB_INPUT_H_MULTI : KB_INPUT_H;
}

// ========== Key layout definitions ==========
static const char* kb_lower[] = {
    "qwertyuiop",
    "asdfghjkl",
    "zxcvbnm"
};

static const char* kb_upper[] = {
    "QWERTYUIOP",
    "ASDFGHJKL",
    "ZXCVBNM"
};

static const char* kb_symbol[] = {
    "1234567890",
    "-/:;()$&@\"",
    ".,?!'#+_%"
};

static const char* const* GetCurrentLayout(void)
{
    switch (g_app.kbMode)
    {
        case KB_UPPER: return kb_upper;
        case KB_SYMBOL: return kb_symbol;
        case KB_PINYIN: return kb_lower;  // Pinyin mode uses lowercase letters
        default: return kb_lower;
    }
}

// ========== Initialization ==========
void Keyboard_Init(void)
{
    g_app.keyboardActive = false;
    g_app.kbMode = KB_LOWER;
    g_app.kbBuffer[0] = 0;
    g_app.kbCursor = 0;
    g_app.kbMaxLen = 256;
    g_app.kbIsPassword = false;

    // Load the pinyin dictionary
    s_pinyin = ime_create("romfs:/pinyin_dict.bin");
    s_candidateIndex = 0;
    s_candidatePage = 0;
}

void Keyboard_Open(const char* initialText, int maxLen, bool isPassword, bool isMultiline)
{
    g_app.keyboardActive = true;
    g_app.kbMode = KB_LOWER;
    g_app.kbMaxLen = maxLen;
    g_app.kbIsPassword = isPassword;
    s_multiline = isMultiline;

    if (initialText)
    {
        strncpy(g_app.kbBuffer, initialText, maxLen - 1);
        g_app.kbBuffer[maxLen - 1] = 0;
    }
    else
    {
        g_app.kbBuffer[0] = 0;
    }
    g_app.kbCursor = strlen(g_app.kbBuffer);

    // Clear the pinyin state
    if (s_pinyin) ime_clear(s_pinyin);
    s_candidateIndex = 0;
    s_candidatePage = 0;
}

void Keyboard_Close(bool confirm)
{
    g_app.keyboardActive = false;
    if (s_pinyin) ime_clear(s_pinyin);
}

bool Keyboard_IsActive(void)
{
    return g_app.keyboardActive;
}

const char* Keyboard_GetText(void)
{
    return g_app.kbBuffer;
}

// ========== Text operations ==========
static void InsertUTF8(const char* str)
{
    int len = strlen(g_app.kbBuffer);
    int slen = strlen(str);
    if (len + slen >= g_app.kbMaxLen - 1) return;

    memmove(g_app.kbBuffer + g_app.kbCursor + slen,
            g_app.kbBuffer + g_app.kbCursor,
            len - g_app.kbCursor + 1);
    memcpy(g_app.kbBuffer + g_app.kbCursor, str, slen);
    g_app.kbCursor += slen;
}

static void InsertChar(char c)
{
    char buf[2] = {c, 0};
    InsertUTF8(buf);
}

static void Backspace(void)
{
    if (g_app.kbCursor <= 0) return;
    int len = strlen(g_app.kbBuffer);
    memmove(g_app.kbBuffer + g_app.kbCursor - 1,
            g_app.kbBuffer + g_app.kbCursor,
            len - g_app.kbCursor + 1);
    g_app.kbCursor--;
}

static void ClearAll(void)
{
    g_app.kbBuffer[0] = 0;
    g_app.kbCursor = 0;
}

// ========== Key drawing ==========
static void DrawKey(float x, float y, float w, float h, const char* label, bool accent, bool func)
{
    u32 borderColor = accent ? COLOR_BLUE_DARK : (func ? COLOR_BTN_GRAY_DARK : COLOR_BORDER_GRAY);
    u32 fillColor = accent ? COLOR_BLUE : (func ? COLOR_BTN_GRAY : COLOR_KEY_BG);
    u32 textColor = (accent || func) ? COLOR_WHITE : COLOR_TEXT_PRIMARY;

    UI_DrawShadow(x, y, w, h, 5);
    UI_DrawRoundRectR(x, y, w, h, 5, fillColor, borderColor);

    if (label)
    {
        float scale = (strlen(label) <= 1) ? 0.55f : 0.4f;
        UI_DrawTextCenter(x + w / 2, y + h / 2 - 8, scale, textColor, label);
    }
}

// ========== Hit testing ==========
static bool Hit(float x, float y, float w, float h, int px, int py)
{
    return px >= (int)x && px < (int)(x + w) && py >= (int)y && py < (int)(y + h);
}

// ========== Commit a candidate ==========
static void CommitCandidate(int index)
{
    if (!s_pinyin) return;
    const char* hanzi = ime_commit(s_pinyin, index);
    if (hanzi)
    {
        InsertUTF8(hanzi);
    }
    s_candidateIndex = 0;
    s_candidatePage = 0;
}

// ========== Physical button handling ==========
bool Keyboard_HandleInput(u32 kDown, u32 kHeld)
{
    if (!g_app.keyboardActive) return false;

    bool pinyinActive = (g_app.kbMode == KB_PINYIN && s_pinyin && ime_active(s_pinyin));

    // B button: in pinyin mode, backspace the pinyin first, otherwise backspace the text
    if (kHeld & KEY_B)
    {
        if (pinyinActive)
        {
            ime_backspace(s_pinyin);
            s_candidateIndex = 0;
            s_candidatePage = 0;
        }
        else
        {
            Backspace();
        }
    }

    // Y button: switch mode (lowercase -> uppercase -> symbols -> pinyin -> lowercase)
    if (kDown & KEY_Y)
    {
        if (g_app.kbMode == KB_LOWER) g_app.kbMode = KB_UPPER;
        else if (g_app.kbMode == KB_UPPER) g_app.kbMode = KB_SYMBOL;
        else if (g_app.kbMode == KB_SYMBOL) g_app.kbMode = KB_PINYIN;
        else g_app.kbMode = KB_LOWER;
        if (s_pinyin) ime_clear(s_pinyin);
        s_candidateIndex = 0;
        s_candidatePage = 0;
    }

    // X button: clear
    if (kDown & KEY_X)
    {
        if (pinyinActive)
        {
            ime_clear(s_pinyin);
            s_candidateIndex = 0;
            s_candidatePage = 0;
        }
        else
        {
            ClearAll();
        }
    }

    // Left/Right: select a candidate in pinyin mode, otherwise move the cursor
    if (pinyinActive)
    {
        if (kDown & KEY_LEFT)
        {
            if (s_candidateIndex > 0) s_candidateIndex--;
        }
        if (kDown & KEY_RIGHT)
        {
            int count = ime_candidate_count(s_pinyin);
            if (s_candidateIndex < count - 1) s_candidateIndex++;
        }
        // Page up/down
        if (kDown & KEY_UP)
        {
            // Page up (complex paging not implemented yet, jump straight to the start)
            s_candidateIndex = 0;
        }
        if (kDown & KEY_DOWN)
        {
            int count = ime_candidate_count(s_pinyin);
            if (count > 0) s_candidateIndex = count - 1;
        }
        // A button: commit the candidate
        if (kDown & KEY_A)
        {
            CommitCandidate(s_candidateIndex);
        }
    }
    else
    {
        if (kDown & KEY_LEFT)
        {
            if (g_app.kbCursor > 0) g_app.kbCursor--;
        }
        if (kDown & KEY_RIGHT)
        {
            if (g_app.kbCursor < (int)strlen(g_app.kbBuffer)) g_app.kbCursor++;
        }
        // A button: newline in multiline mode, confirm in single-line mode
        if (kDown & KEY_A)
        {
            if (s_multiline)
                InsertChar('\n');
            else
            {
                g_app.keyboardActive = false;
                return true;
            }
        }
    }

    // START: confirm and close
    if (kDown & KEY_START)
    {
        // If there's uncommitted pinyin, commit the first candidate first
        if (pinyinActive)
        {
            CommitCandidate(0);
        }
        g_app.keyboardActive = false;
        return true;
    }

    // SELECT: cancel and close
    if (kDown & KEY_SELECT)
    {
        g_app.keyboardActive = false;
        return true;
    }

    return false;
}

// ========== Touch handling ==========
bool Keyboard_HandleTouch(touchPosition* touch)
{
    if (!g_app.keyboardActive) return false;

    int tx = touch->px;
    int ty = touch->py;

    bool pinyinActive = (g_app.kbMode == KB_PINYIN && s_pinyin && ime_active(s_pinyin));

    // Tap on the candidate bar (in pinyin mode)
    if (pinyinActive && ty >= KB_CAND_Y && ty < KB_CAND_Y + KB_CAND_H)
    {
        int count = ime_candidate_count(s_pinyin);
        // Each candidate is about 40px wide, starting at x=8
        for (int i = 0; i < count && i < 7; i++)
        {
            int cx = 8 + i * 44;
            if (tx >= cx && tx < cx + 40)
            {
                CommitCandidate(i);
                return false;
            }
        }
        return false;
    }

    const char* const* layout = GetCurrentLayout();
    bool isSymbolHit = (g_app.kbMode == KB_SYMBOL);
    float rowYs[] = {KB_Y(KB_ROW1_Y), KB_Y(KB_ROW2_Y), KB_Y(KB_ROW3_Y)};
    float rowXs[] = {4, isSymbolHit ? 4.0f : 19.0f, isSymbolHit ? 0.0f : 50.0f};
    float rowSteps[] = {KB_KEY_STEP, KB_KEY_STEP, isSymbolHit ? 30.0f : (float)KB_KEY_STEP};

    for (int row = 0; row < 3; row++)
    {
        const char* keys = layout[row];
        int count = strlen(keys);
        for (int col = 0; col < count; col++)
        {
            float x = rowXs[row] + col * rowSteps[row];
            if (Hit(x, rowYs[row], KB_KEY_W, KB_KEY_H, tx, ty))
            {
                char c = keys[col];
                if (g_app.kbMode == KB_PINYIN && s_pinyin)
                {
                    // Pinyin mode: input a pinyin letter
                    ime_input(s_pinyin, c);
                    s_candidateIndex = 0;
                    s_candidatePage = 0;
                }
                else
                {
                    InsertChar(c);
                }
                return false;
            }
        }
    }

    // Delete key
    if (Hit(KB_DEL_X, KB_Y(KB_ROW3_Y), KB_DEL_W, KB_KEY_H, tx, ty))
    {
        if (pinyinActive)
        {
            ime_backspace(s_pinyin);
            s_candidateIndex = 0;
        }
        else
        {
            Backspace();
        }
        return false;
    }

    // Case / Chinese-English toggle key
    if (Hit(KB_BTN_LANG_X, KB_Y(KB_ACTION_Y), KB_BTN_LANG_W, KB_ACTION_H, tx, ty))
    {
        if (g_app.kbMode == KB_LOWER) g_app.kbMode = KB_UPPER;
        else if (g_app.kbMode == KB_UPPER) g_app.kbMode = KB_PINYIN;
        else if (g_app.kbMode == KB_PINYIN) g_app.kbMode = KB_LOWER;
        else g_app.kbMode = KB_LOWER;
        if (s_pinyin) ime_clear(s_pinyin);
        s_candidateIndex = 0;
        return false;
    }

    // Symbol toggle
    if (Hit(KB_BTN_SYM_X, KB_Y(KB_ACTION_Y), KB_BTN_SYM_W, KB_ACTION_H, tx, ty))
    {
        g_app.kbMode = (g_app.kbMode == KB_SYMBOL) ? KB_LOWER : KB_SYMBOL;
        if (s_pinyin) ime_clear(s_pinyin);
        s_candidateIndex = 0;
        return false;
    }

    // Space
    if (Hit(KB_BTN_SPACE_X, KB_Y(KB_ACTION_Y), KB_BTN_SPACE_W, KB_ACTION_H, tx, ty))
    {
        if (pinyinActive)
        {
            // Space commits the first candidate
            CommitCandidate(0);
        }
        else
        {
            InsertChar(' ');
        }
        return false;
    }

    // Cancel
    if (Hit(KB_BTN_CANCEL_X, KB_Y(KB_ACTION_Y), KB_BTN_CANCEL_W, KB_ACTION_H, tx, ty))
    {
        g_app.keyboardActive = false;
        return true;
    }

    // OK
    if (Hit(KB_BTN_OK_X, KB_Y(KB_ACTION_Y), KB_BTN_OK_W, KB_ACTION_H, tx, ty))
    {
        if (pinyinActive)
        {
            CommitCandidate(0);
        }
        g_app.keyboardActive = false;
        return true;
    }

    return false;
}

// ========== Draw the candidate bar ==========
static void DrawCandidates(void)
{
    if (!s_pinyin || !ime_active(s_pinyin)) return;

    // Background
    UI_DrawRect(0, KB_CAND_Y, 320, KB_CAND_H, C2D_Color32(0xF5, 0xEE, 0xD8, 0xFF));
    UI_DrawRect(0, KB_CAND_Y + KB_CAND_H - 1, 320, 1, COLOR_BORDER_GRAY);

    // Show the current pinyin
    const char* py = ime_buffer(s_pinyin);
    UI_DrawText(8, 8, 0.45f, COLOR_BLUE, py);

    // Show the candidates
    int count = ime_candidate_count(s_pinyin);
    int startX = 8 + (int)strlen(py) * 8 + 8;
    for (int i = 0; i < count && i < 7; i++)
    {
        const char* cand = ime_candidate(s_pinyin, i);
        if (!cand) break;
        int cx = startX + i * 40;
        if (cx > 300) break;

        // Selection highlight
        if (i == s_candidateIndex)
        {
            UI_DrawRoundRectR(cx - 2, 4, 36, 24, 4, COLOR_SELECTED_BG, COLOR_BLUE);
        }

        // Number label
        char num[4];
        snprintf(num, sizeof(num), "%d.", i + 1);
        UI_DrawText(cx, 8, 0.35f, COLOR_TEXT_SECONDARY, num);
        // Candidate
        UI_DrawText(cx + 12, 6, 0.5f, COLOR_TEXT_PRIMARY, cand);
    }
}

// ========== Drawing ==========
// Draw multiline text into the input area (splits on \n, auto-wraps)
static void DrawMultilineInput(void)
{
    int inputH = KB_INPUT_H_ACTUAL();
    int lineH = 16; // Height per line
    int maxLines = (inputH - 6) / lineH;
    if (maxLines < 1) maxLines = 1;

    // Find the line the cursor is on
    int lineCount = 1;
    int cursorLine = 0;
    int lineStart[64];
    lineStart[0] = 0;

    for (int i = 0; g_app.kbBuffer[i] && lineCount < 64; i++)
    {
        if (g_app.kbBuffer[i] == '\n')
        {
            lineStart[lineCount] = i + 1;
            if (i < g_app.kbCursor) cursorLine = lineCount;
            lineCount++;
        }
    }

    // Compute the scroll offset (to keep the cursor's line visible)
    int scrollLine = 0;
    if (cursorLine >= maxLines)
        scrollLine = cursorLine - maxLines + 1;

    // Draw the visible lines
    int drawY = KB_INPUT_Y + 4;
    for (int i = scrollLine; i < lineCount && i < scrollLine + maxLines; i++)
    {
        int start = lineStart[i];
        int end;
        if (i < lineCount - 1)
        {
            end = lineStart[i + 1] - 1; // -1 to skip \n
        }
        else
        {
            end = strlen(g_app.kbBuffer);
        }

        int len = end - start;
        if (len > 38) len = 38; // Max 38 characters per line

        char lineBuf[40];
        if (len > 0)
        {
            strncpy(lineBuf, g_app.kbBuffer + start, len);
            lineBuf[len] = 0;
        }
        else
        {
            lineBuf[0] = 0;
        }

        UI_DrawText(10, drawY, 0.45f, COLOR_TEXT_PRIMARY, lineBuf);

        // If the cursor is on this line, draw it
        if (i == cursorLine)
        {
            int cursorPos = g_app.kbCursor - start;
            if (cursorPos > len) cursorPos = len;
            UI_DrawRect(10 + cursorPos * 7, drawY - 1, 1, 14, COLOR_BLUE);
        }

        drawY += lineH;
    }
}

void Keyboard_Draw(void)
{
    if (!g_app.keyboardActive) return;

    // Background
    C2D_TargetClear(botTarget, COLOR_PAGE_BG);
    C2D_SceneBegin(botTarget);

    int inputH = KB_INPUT_H_ACTUAL();

    // Candidate bar (in pinyin mode)
    if (g_app.kbMode == KB_PINYIN)
    {
        DrawCandidates();
    }
    else
    {
        // Normal mode top title bar
        UI_DrawRect(0, 0, 320, 32, C2D_Color32(0xF5, 0xEE, 0xD8, 0xFF));
        UI_DrawRect(0, 31, 320, 1, COLOR_BORDER_GRAY);

        const char* title;
        if (g_app.kbIsPassword) title = "Password";
        else if (s_multiline) title = "Body";
        else title = "Input";
        UI_DrawText(8, 8, 0.5f, COLOR_TEXT_SECONDARY, title);

        char countBuf[24];
        int len = strlen(g_app.kbBuffer);
        snprintf(countBuf, sizeof(countBuf), "%d/%d", len, g_app.kbMaxLen - 1);
        UI_DrawText(260, 8, 0.45f, COLOR_TEXT_SECONDARY, countBuf);
    }

    // Input display area
    UI_DrawRoundRectR(4, KB_INPUT_Y, 312, inputH, 5, COLOR_WHITE, COLOR_BORDER_GRAY);

    if (s_multiline)
    {
        // Multiline mode
        DrawMultilineInput();
    }
    else if (g_app.kbIsPassword)
    {
        int maxChars = 38;
        int showLen = strlen(g_app.kbBuffer);
        if (showLen > maxChars) showLen = maxChars;
        char stars[64];
        for (int i = 0; i < showLen; i++) stars[i] = '*';
        stars[showLen] = 0;
        UI_DrawText(10, KB_INPUT_Y + 7, 0.5f, COLOR_TEXT_PRIMARY, stars);
    }
    else
    {
        int maxChars = 38;
        int len = strlen(g_app.kbBuffer);
        int start = 0;
        if (len > maxChars)
        {
            if (g_app.kbCursor > maxChars - 5)
                start = g_app.kbCursor - (maxChars - 5);
        }
        int visibleLen = len - start;
        if (visibleLen > maxChars) visibleLen = maxChars;

        char display[64];
        strncpy(display, g_app.kbBuffer + start, visibleLen);
        display[visibleLen] = 0;
        UI_DrawText(10, KB_INPUT_Y + 7, 0.5f, COLOR_TEXT_PRIMARY, display);

        int drawCursor = g_app.kbCursor - start;
        if (drawCursor < 0) drawCursor = 0;
        if (drawCursor > visibleLen) drawCursor = visibleLen;
        UI_DrawRect(10 + drawCursor * 8, KB_INPUT_Y + 5, 1, 18, COLOR_BLUE);
    }

    // Three rows of keys (using the dynamic Y)
    const char* const* layout = GetCurrentLayout();
    bool isSymbol = (g_app.kbMode == KB_SYMBOL);
    // Symbol mode: no row indents, third row's 9 keys packed tightly (step 30) to leave room for the delete key
    float rowXs[] = {4, isSymbol ? 4.0f : 19.0f, isSymbol ? 0.0f : 50.0f};
    float rowSteps[] = {KB_KEY_STEP, KB_KEY_STEP, isSymbol ? 30.0f : (float)KB_KEY_STEP};
    float rowYs[] = {KB_Y(KB_ROW1_Y), KB_Y(KB_ROW2_Y), KB_Y(KB_ROW3_Y)};

    for (int row = 0; row < 3; row++)
    {
        const char* keys = layout[row];
        int count = strlen(keys);
        for (int col = 0; col < count; col++)
        {
            float x = rowXs[row] + col * rowSteps[row];
            char buf[2] = {keys[col], 0};
            DrawKey(x, rowYs[row], KB_KEY_W, KB_KEY_H, buf, false, false);
        }
    }

    // Delete key
    DrawKey(KB_DEL_X, KB_Y(KB_ROW3_Y), KB_DEL_W, KB_KEY_H, "Del", false, true);

    // Bottom function keys
    const char* langLabel;
    if (g_app.kbMode == KB_LOWER) langLabel = "abc";
    else if (g_app.kbMode == KB_UPPER) langLabel = "ABC";
    else if (g_app.kbMode == KB_PINYIN) langLabel = "CN";
    else langLabel = "abc";

    int actionY = KB_Y(KB_ACTION_Y);
    DrawKey(KB_BTN_LANG_X, actionY, KB_BTN_LANG_W, KB_ACTION_H, langLabel,
            g_app.kbMode == KB_PINYIN, true);
    DrawKey(KB_BTN_SYM_X, actionY, KB_BTN_SYM_W, KB_ACTION_H,
            g_app.kbMode == KB_SYMBOL ? "abc" : "123", false, true);
    DrawKey(KB_BTN_SPACE_X, actionY, KB_BTN_SPACE_W, KB_ACTION_H, "Space", false, true);
    DrawKey(KB_BTN_CANCEL_X, actionY, KB_BTN_CANCEL_W, KB_ACTION_H, "Cancel", false, true);
    DrawKey(KB_BTN_OK_X, actionY, KB_BTN_OK_W, KB_ACTION_H, "OK", true, false);

    // Bottom hint
    const char* hint;
    if (s_multiline)
        hint = "Y:Switch X:Clear B:Back A:Newline START:OK";
    else if (g_app.kbMode == KB_PINYIN)
        hint = "Y:Switch X:Clear <-> Select A:OK Space:Select";
    else
        hint = "Y:Switch X:Clear B:Back START:OK";
    UI_DrawText(8, actionY + KB_ACTION_H + 3, 0.35f, COLOR_TEXT_SECONDARY, hint);
}
