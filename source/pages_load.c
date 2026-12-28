// pages_load.c - Loading page, network error page, no-account popup
#include "pages.h"
#include "ui.h"
#include "network.h"
#include "accounts.h"
#include "email.h"
#include <sys/stat.h>
#include <math.h>

// Loading steps
#define LOAD_STEPS 5
static bool s_stepDone[LOAD_STEPS] = {false};
static bool s_stepOk[LOAD_STEPS] = {false};

// Popup type
typedef enum {
    POPUP_NONE = 0,
    POPUP_NO_ACCOUNT,
    POPUP_NETWORK_ERROR
} PopupType;

static PopupType s_popup = POPUP_NONE;

// Title "D" icon
static C2D_SpriteSheet s_logoSheet = NULL;
static C2D_Image s_logoIcon;

static void LoadLogo(void)
{
    if (!s_logoSheet)
    {
        s_logoSheet = C2D_SpriteSheetLoad("romfs:/logo_d.t3x");
        if (s_logoSheet)
            s_logoIcon = C2D_SpriteSheetGetImage(s_logoSheet, 0);
    }
}
static int s_popupStep = 0; // Popup animation progress 0-15

// Execute a loading step
static void ExecuteStep(int step)
{
    if (s_stepDone[step]) return;
    s_stepDone[step] = true;

    switch (step)
    {
        case 0: s_stepOk[step] = true; break;
        case 1:
            mkdir("sdmc:/3ds", 0777);
            mkdir("sdmc:/3ds/Mail3DS", 0777);
            {
                struct stat st;
                s_stepOk[step] = (stat("sdmc:/3ds/Mail3DS", &st) == 0 && (st.st_mode & S_IFDIR));
            }
            break;
        case 2:
            Accounts_Init();
            s_stepOk[step] = Accounts_LoadConfig();
            if (!s_stepOk[step]) s_stepOk[step] = true;
            break;
        case 3:
            {
                FILE* f = fopen("romfs:/ui-menu-font.bcfnt", "rb");
                if (f) { fclose(f); s_stepOk[step] = true; }
                else { s_stepOk[step] = false; }
            }
            break;
        case 4:
            s_stepOk[step] = Network_Init();
            break;
    }
}

// Draw a rotating spinner (8 dots arranged in a circle)
static void DrawSpinner(float cx, float cy, float radius)
{
    int frame = g_app.frameCount % 48; // 48 frames per rotation
    for (int i = 0; i < 8; i++)
    {
        float angle = (i * 45.0f - 90.0f) * 3.14159f / 180.0f;
        float px = cx + cosf(angle) * radius;
        float py = cy + sinf(angle) * radius;
        // Compute opacity based on the current frame to produce a rotating effect
        int diff = (i - (frame / 6) + 8) % 8;
        int alpha;
        if (diff == 0) alpha = 220;
        else if (diff == 1) alpha = 180;
        else if (diff == 2) alpha = 140;
        else if (diff == 3) alpha = 100;
        else if (diff == 4) alpha = 70;
        else alpha = 40;
        u32 color = C2D_Color32(0x42, 0x42, 0x42, alpha);
        C2D_DrawRectSolid(px - 2, py - 2, 0.5f, 4, 4, color);
    }
}

// Draw the top-screen title (shared by the loading screen and popups)
static void DrawTopScreen(void)
{
    C2D_TargetClear(topTarget, COLOR_PAGE_BG);
    C2D_SceneBegin(topTarget);

    LoadLogo();

    // "3" scaled up 2x (scale=2.6), bold red
    float scale3 = 2.6f;
    float scaleRest = 1.3f;
    const char* text3 = "3";
    const char* textS = "S";
    const char* textRest = "Mail";

    // Measure the width of each part
    float w3 = UI_MeasureText(scale3, text3);
    float wS = UI_MeasureText(scaleRest, textS);
    float wRest = UI_MeasureText(scaleRest, textRest);
    float iconSize = 48.0f;
    float gap = 4.0f;
    float totalW = w3 + gap + iconSize + gap + wS + wRest;
    float startX = (SCREEN_TOP_W - totalW) / 2;

    // Draw "3" (bold, red, y=65)
    for (int dy = 0; dy <= 1; dy++)
        for (int dx = 0; dx <= 1; dx++)
            UI_DrawText(startX + dx, 65 + dy, scale3, COLOR_RED, text3);

    // Draw the "D" icon (y=72)
    if (s_logoSheet && s_logoIcon.subtex)
        C2D_DrawImageAt(s_logoIcon, startX + w3 + gap, 72, 0.5f, NULL, iconSize/48, iconSize/48);

    // Draw "S" (bold, black, y=80)
    float sX = startX + w3 + gap + iconSize + gap;
    for (int dy = 0; dy <= 1; dy++)
        for (int dx = 0; dx <= 1; dx++)
            UI_DrawText(sX + dx, 80 + dy, scaleRest, COLOR_TEXT_PRIMARY, textS);

    // Draw "Mail" (bold, black, y=90)
    for (int dy = 0; dy <= 1; dy++)
        for (int dx = 0; dx <= 1; dx++)
            UI_DrawText(sX + wS + dx, 90 + dy, scaleRest, COLOR_TEXT_PRIMARY, textRest);
}

// Draw the "loading" card on the bottom screen
static void DrawLoadingCard(void)
{
    // Cream-colored rounded card
    float cardX = 12, cardY = 20, cardW = 296, cardH = 200;
    UI_DrawShadow(cardX, cardY, cardW, cardH, 8);
    UI_DrawRoundRectR(cardX, cardY, cardW, cardH, 8, C2D_Color32(0xF8, 0xF3, 0xE1, 0xFF), C2D_Color32(0xD7, 0xCE, 0xB0, 0xFF));

    // Spinner
    DrawSpinner(SCREEN_BOT_W / 2, 95, 20);

    // Loading text
    UI_DrawTextCenter(SCREEN_BOT_W/2, 130, 0.5f, COLOR_TEXT_PRIMARY, "Connecting");
    // Animated dots
    int dotPhase = (g_app.frameCount / 20) % 4;
    char dots[5] = "";
    for (int i = 0; i < dotPhase; i++) dots[i] = '.';
    char loadText[32];
    snprintf(loadText, sizeof(loadText), "Loading mail%s", dots);
    UI_DrawTextCenter(SCREEN_BOT_W/2, 155, 0.45f, COLOR_TEXT_SECONDARY, loadText);
}

// Draw the no-account popup
static void DrawNoAccountPopup(void)
{
    // Semi-transparent gray overlay
    C2D_DrawRectSolid(0, 0, 0, SCREEN_BOT_W, SCREEN_BOT_H, C2D_Color32(0, 0, 0, 100));

    // Popup animation (fade-in + slight scale)
    if (s_popupStep < 16) s_popupStep++;
    float scale = 0.9f + (s_popupStep / 16.0f) * 0.1f;
    int alpha = (int)(255 * s_popupStep / 16);

    float cardW = 260 * scale;
    float cardH = 160 * scale;
    float cardX = (SCREEN_BOT_W - cardW) / 2;
    float cardY = (SCREEN_BOT_H - cardH) / 2;

    // Shadow
    UI_DrawShadow(cardX, cardY, cardW, cardH, 8);
    // Card
    u32 cardBg = C2D_Color32(0xF8, 0xF3, 0xE1, alpha);
    u32 cardBorder = C2D_Color32(0xD7, 0xCE, 0xB0, alpha);
    UI_DrawRoundRectR(cardX, cardY, cardW, cardH, 8, cardBg, cardBorder);

    // Text
    u32 textColor = C2D_Color32(0x21, 0x21, 0x21, alpha);
    u32 subTextColor = C2D_Color32(0x75, 0x75, 0x75, alpha);
    UI_DrawTextCenter(SCREEN_BOT_W/2, cardY + 40*scale, 0.5f, textColor, "No account added");
    UI_DrawTextCenter(SCREEN_BOT_W/2, cardY + 65*scale, 0.45f, subTextColor, "Please add an email account");

    // Add button
    float btnW = 100, btnH = 36;
    float btnX = (SCREEN_BOT_W - btnW) / 2;
    float btnY = cardY + 100*scale;
    UI_DrawShadow(btnX, btnY, btnW, btnH, 6);
    UI_DrawRoundRectR(btnX, btnY, btnW, btnH, 6, COLOR_BLUE, COLOR_BLUE_DARK);
    UI_DrawTextCenter(SCREEN_BOT_W/2, btnY + 10, 0.5f, COLOR_WHITE, "Add");
}

// ========== Loading page ==========
void Page_LoadDraw(void)
{
    DrawTopScreen();

    // Bottom screen
    C2D_TargetClear(botTarget, COLOR_PAGE_BG);
    C2D_SceneBegin(botTarget);

    if (s_popup == POPUP_NO_ACCOUNT)
    {
        // No-account popup (background is white, popup overlays it)
        DrawNoAccountPopup();
    }
    else if (s_popup == POPUP_NETWORK_ERROR)
    {
        // Network error popup
        C2D_DrawRectSolid(0, 0, 0, SCREEN_BOT_W, SCREEN_BOT_H, C2D_Color32(0, 0, 0, 100));
        if (s_popupStep < 16) s_popupStep++;
        float cardW = 260, cardH = 140;
        float cardX = (SCREEN_BOT_W - cardW)/2;
        float cardY = (SCREEN_BOT_H - cardH)/2;
        UI_DrawShadow(cardX, cardY, cardW, cardH, 8);
        UI_DrawRoundRectR(cardX, cardY, cardW, cardH, 8, COLOR_WHITE, COLOR_BORDER_GRAY);
        UI_DrawTextCenter(SCREEN_BOT_W/2, cardY+35, 0.55f, COLOR_RED, "Network Error");
        UI_DrawTextCenter(SCREEN_BOT_W/2, cardY+60, 0.4f, COLOR_TEXT_SECONDARY, "Check your network and retry");
        float btnW=80, btnH=32, btnX=(SCREEN_BOT_W-btnW)/2, btnY=cardY+90;
        UI_DrawShadow(btnX, btnY, btnW, btnH, 6);
        UI_DrawRoundRectR(btnX, btnY, btnW, btnH, 6, COLOR_BLUE, COLOR_BLUE_DARK);
        UI_DrawTextCenter(SCREEN_BOT_W/2, btnY+8, 0.45f, COLOR_WHITE, "Retry");
    }
    else
    {
        // Loading
        DrawLoadingCard();
    }
}

void Page_LoadUpdate(u32 kDown)
{
    // If a popup is showing, handle popup input
    if (s_popup == POPUP_NO_ACCOUNT)
    {
        // A button = Add account
        if (kDown & KEY_A)
        {
            g_app.currentPage = PAGE_ADD_ACCOUNT;
            g_app.addEmailBuf[0] = 0;
            g_app.addPassBuf[0] = 0;
            g_app.activeInputField = -1;
            return;
        }
        if (hidKeysHeld() & KEY_TOUCH)
        {
            touchPosition touch;
            hidTouchRead(&touch);
            float cardH = 160;
            float cardY = (SCREEN_BOT_H - cardH)/2;
            float btnW = 100, btnH = 36;
            float btnX = (SCREEN_BOT_W - btnW)/2;
            float btnY = cardY + 100;
            if (touch.px >= btnX && touch.px <= btnX+btnW &&
                touch.py >= btnY && touch.py <= btnY+btnH)
            {
                g_app.currentPage = PAGE_ADD_ACCOUNT;
                g_app.addEmailBuf[0] = 0;
                g_app.addPassBuf[0] = 0;
                g_app.activeInputField = -1;
            }
        }
        return;
    }

    if (s_popup == POPUP_NETWORK_ERROR)
    {
        if (kDown & KEY_A)
        {
            s_popup = POPUP_NONE;
            s_popupStep = 0;
            g_app.loadProgress = 0;
            g_app.loadStep = 0;
            for (int i = 0; i < LOAD_STEPS; i++) { s_stepDone[i]=false; s_stepOk[i]=false; }
            return;
        }
        if (hidKeysHeld() & KEY_TOUCH)
        {
            touchPosition touch;
            hidTouchRead(&touch);
            float cardH=140, cardY=(SCREEN_BOT_H-cardH)/2;
            float btnW=80, btnH=32, btnX=(SCREEN_BOT_W-btnW)/2, btnY=cardY+90;
            if (touch.px >= btnX && touch.px <= btnX+btnW &&
                touch.py >= btnY && touch.py <= btnY+btnH)
            {
                s_popup = POPUP_NONE;
                s_popupStep = 0;
                g_app.loadProgress = 0;
                g_app.loadStep = 0;
                for (int i = 0; i < LOAD_STEPS; i++) { s_stepDone[i]=false; s_stepOk[i]=false; }
            }
        }
        return;
    }

    // Execute loading steps
    if (g_app.loadStep >= 0 && g_app.loadStep < LOAD_STEPS)
    {
        ExecuteStep(g_app.loadStep);
        if (s_stepDone[g_app.loadStep] && !s_stepOk[g_app.loadStep])
        {
            if (g_app.loadStep == 3)
            {
                g_app.loadError = true;
                s_popup = POPUP_NETWORK_ERROR;
                s_popupStep = 0;
                return;
            }
        }
    }

    g_app.loadProgress++;
    int newStep = g_app.loadProgress * LOAD_STEPS / 240;
    if (newStep >= LOAD_STEPS) newStep = LOAD_STEPS - 1;
    g_app.loadStep = newStep;

    // Loading complete (4 seconds)
    if (g_app.loadProgress >= 240)
    {
        g_app.loadProgress = 240;
        ExecuteStep(LOAD_STEPS - 1);

        if (g_app.loadError)
        {
            s_popup = POPUP_NETWORK_ERROR;
            s_popupStep = 0;
            return;
        }

        if (Accounts_GetCount() == 0)
        {
            s_popup = POPUP_NO_ACCOUNT;
            s_popupStep = 0;
        }
        else
        {
            g_app.fetchFinished = false;  // Trigger the main screen to fetch real mail
            g_app.currentPage = PAGE_MAIN;
        }
    }
}

// ========== Network error page (kept for compatibility, but the popup is actually used) ==========
void Page_NetworkErrorDraw(void)
{
    DrawTopScreen();
    C2D_TargetClear(botTarget, COLOR_PAGE_BG);
    C2D_SceneBegin(botTarget);
    DrawLoadingCard();
}

void Page_NetworkErrorUpdate(touchPosition* touch, u32 kDown)
{
    (void)touch;
    Page_LoadUpdate(kDown);
}

// ========== No-account page (kept for compatibility, but the popup is actually used) ==========
void Page_NoAccountDraw(void)
{
    DrawTopScreen();
    C2D_TargetClear(botTarget, COLOR_PAGE_BG);
    C2D_SceneBegin(botTarget);
    DrawNoAccountPopup();
}

void Page_NoAccountUpdate(touchPosition* touch, u32 kDown)
{
    (void)touch;
    (void)kDown;
    // Popup handling is in Page_LoadUpdate
}
