// html_render.c - Lightweight HTML rich-text parsing and rendering
// State machine + style stack, streaming layout, fits the 3DS top screen's 400px width
#include "html_render.h"
#include "ui.h"
#include <citro2d.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <stdio.h>

// ========== Config ==========
#define MAX_LINES 512
#define MAX_SPANS 10
#define MAX_TAG_DEPTH 20
#define SPAN_TEXT_LEN 128
#define MAX_LIST_DEPTH 8

// ========== Data structures ==========

// Text span (a styled piece of text within a line)
typedef struct {
    char text[SPAN_TEXT_LEN];
    u32 color;
    float scale;
    u8 underline;
    u8 bold;
} Span;

// Image type (always shown as a text placeholder, images are never downloaded)
enum {
    IMG_PLACEHOLDER = 0,  // [Image] (CID inline image)
    IMG_EXTERNAL          // [External image]
};

// Render line
typedef struct {
    Span spans[MAX_SPANS];
    int spanCount;
    u8 align;       // HtmlAlign
    int indent;     // Left margin in pixels
    u8 isHR;        // Horizontal rule
    u8 isImage;     // Image placeholder
    u8 imgType;     // Image type
    char imgCid[128]; // CID identifier
    int imgWidth;   // Image width
    int imgHeight;  // Image height
    float spacing;  // Extra spacing after the paragraph
} RenderLine;

// Style stack frame
typedef struct {
    u32 color;
    float scale;
    u8 underline;
    u8 bold;
    u8 align;
    int indent;
} StyleFrame;

// ========== Global state ==========
static RenderLine g_lines[MAX_LINES];
static int g_lineCount = 0;
static int g_curLine = 0;       // Line currently being built
static StyleFrame g_styleStack[MAX_TAG_DEPTH];
static int g_styleDepth = 0;
static int g_listDepth = 0;
static int g_listCounters[MAX_LIST_DEPTH]; // ol item number
static u8 g_listOrdered[MAX_LIST_DEPTH];   // 1=ol, 0=ul
static float g_baseScale = 0.45f;
static int g_maxWidth = 368;
static bool g_skipContent = false;  // Skip script/style content

static int g_skipDepth = 0;

// ========== Helper functions ==========

// Current style
static StyleFrame* cur_style(void) {
    if (g_styleDepth > 0) return &g_styleStack[g_styleDepth - 1];
    static StyleFrame def = { HTML_COLOR_BLACK, 0.45f, 0, 0, HTML_ALIGN_LEFT, 0 };
    return &def;
}

static void push_style(void) {
    if (g_styleDepth >= MAX_TAG_DEPTH) return;
    if (g_styleDepth > 0)
        g_styleStack[g_styleDepth] = g_styleStack[g_styleDepth - 1];
    else {
        g_styleStack[0].color = HTML_COLOR_BLACK;
        g_styleStack[0].scale = g_baseScale;
        g_styleStack[0].underline = 0;
        g_styleStack[0].bold = 0;
        g_styleStack[0].align = HTML_ALIGN_LEFT;
        g_styleStack[0].indent = 0;
    }
    g_styleDepth++;
}

static void pop_style(void) {
    if (g_styleDepth > 0) g_styleDepth--;
}

// Color parsing: supports #RGB #RRGGBB rgb(r,g,b) and named colors
static u32 parse_color(const char* str) {
    if (!str || !*str) return HTML_COLOR_BLACK;
    while (*str == ' ') str++;

    if (*str == '#') {
        str++;
        int len = strlen(str);
        u32 r=0, g=0, b=0;
        if (len >= 6) {
            sscanf(str, "%2x%2x%2x", &r, &g, &b);
        } else if (len >= 3) {
            r = (str[0] >= 'a' ? str[0]-'a'+10 : str[0]-'0') * 17;
            g = (str[1] >= 'a' ? str[1]-'a'+10 : str[1]-'0') * 17;
            b = (str[2] >= 'a' ? str[2]-'a'+10 : str[2]-'0') * 17;
        }
        return 0xFF000000 | (r << 16) | (g << 8) | b;
    }

    // rgb(r,g,b)
    if (strncasecmp(str, "rgb", 3) == 0) {
        const char* p = strchr(str, '(');
        if (p) {
            int r=0, g=0, b=0;
            sscanf(p+1, "%d,%d,%d", &r, &g, &b);
            return 0xFF000000 | ((r&0xFF)<<16) | ((g&0xFF)<<8) | (b&0xFF);
        }
    }

    // Named colors
    if (strncasecmp(str, "red", 3) == 0) return 0xFFFF0000;
    if (strncasecmp(str, "blue", 4) == 0) return 0xFF0000FF;
    if (strncasecmp(str, "green", 5) == 0) return 0xFF008000;
    if (strncasecmp(str, "gray", 4) == 0 || strncasecmp(str, "grey", 4) == 0) return 0xFF808080;
    if (strncasecmp(str, "black", 5) == 0) return 0xFF000000;
    if (strncasecmp(str, "white", 5) == 0) return 0xFFFFFFFF;
    if (strncasecmp(str, "orange", 6) == 0) return 0xFFFFA500;
    if (strncasecmp(str, "yellow", 6) == 0) return 0xFFFFFF00;

    return HTML_COLOR_BLACK;
}

// Extract the color value from a style attribute
static const char* extract_style_color(const char* style) {
    const char* p = strstr(style, "color:");
    if (!p) p = strstr(style, "color :");
    if (p) {
        p = strchr(p, ':');
        if (p) {
            p++;
            while (*p == ' ') p++;
            return p;
        }
    }
    return NULL;
}

// Extract the text-align value from a style attribute
static int extract_style_align(const char* style) {
    const char* p = strstr(style, "text-align");
    if (!p) return -1;
    p = strchr(p, ':');
    if (!p) return -1;
    p++;
    while (*p == ' ') p++;
    if (strncasecmp(p, "center", 6) == 0) return HTML_ALIGN_CENTER;
    if (strncasecmp(p, "right", 5) == 0) return HTML_ALIGN_RIGHT;
    if (strncasecmp(p, "left", 4) == 0) return HTML_ALIGN_LEFT;
    return -1;
}

// Decode an HTML entity, return the decoded character, advance p past the entity
static u32 decode_entity(const char** p) {
    const char* s = *p;
    if (*s != '&') return 0;
    s++;

    // &#number;
    if (*s == '#') {
        s++;
        int num = 0;
        if (*s == 'x' || *s == 'X') {
            s++;
            while (isxdigit((unsigned char)*s)) {
                num = num * 16 + (isdigit((unsigned char)*s) ? *s-'0' :
                      (tolower((unsigned char)*s)-'a'+10));
                s++;
            }
        } else {
            while (isdigit((unsigned char)*s)) {
                num = num * 10 + (*s - '0');
                s++;
            }
        }
        if (*s == ';') s++;
        *p = s;
        return num;
    }

    // Named entities
    struct { const char* name; u32 ch; } entities[] = {
        {"amp;", '&'}, {"lt;", '<'}, {"gt;", '>'}, {"quot;", '"'},
        {"nbsp;", ' '}, {"apos;", '\''}, {"copy;", 0xA9}, {"reg;", 0xAE},
        {"mdash;", 0x2014}, {"ndash;", 0x2013}, {"hellip;", 0x2026},
        {NULL, 0}
    };
    for (int i = 0; entities[i].name; i++) {
        int len = strlen(entities[i].name);
        if (strncasecmp(s, entities[i].name, len) == 0) {
            *p = s + len;
            return entities[i].ch;
        }
    }

    // Unknown entity, return as-is
    *p = s;
    return '&';
}

// ========== Line management ==========

static void new_line(void) {
    if (g_curLine >= MAX_LINES - 1) return;
    // If the current line has content, commit it
    if (g_lines[g_curLine].spanCount > 0 || g_lines[g_curLine].isHR ||
        g_lines[g_curLine].isImage) {
        g_curLine++;
    }
    g_lineCount = g_curLine + 1;
    // Initialize the new line
    memset(&g_lines[g_curLine], 0, sizeof(RenderLine));
    StyleFrame* st = cur_style();
    g_lines[g_curLine].align = st->align;
    g_lines[g_curLine].indent = st->indent;
}

static void ensure_line(void) {
    if (g_lineCount == 0) {
        memset(&g_lines[0], 0, sizeof(RenderLine));
        g_lineCount = 1;
        g_curLine = 0;
        StyleFrame* st = cur_style();
        g_lines[0].align = st->align;
        g_lines[0].indent = st->indent;
    }
}

// Add a span to the current line, handling line wrapping
static void add_span(const char* text, const char* textEnd, u32 color,
                     float scale, u8 underline, u8 bold)
{
    if (!text || text >= textEnd) return;

    // Light-colored text (e.g. white) is hard to read on the cream background, swap for dark gray #555555
    {
        u8 cr = color & 0xFF;
        u8 cg = (color >> 8) & 0xFF;
        u8 cb = (color >> 16) & 0xFF;
        // Relative luminance (0-255); above 170 is considered too light
        float lum = 0.299f * cr + 0.587f * cg + 0.114f * cb;
        if (lum > 170.0f)
            color = C2D_Color32(0x55, 0x55, 0x55, 0xFF);
    }

    ensure_line();

    const char* p = text;
    // A single text node can be much larger than 127 bytes (e.g. a long run of
    // continuous CJK text). It must be chunked in a loop at <=SPAN_TEXT_LEN-1 byte
    // boundaries that fall on complete UTF-8 character boundaries, and must never
    // stop at byte 127 and discard the remaining text (older versions truncated
    // long paragraphs).
    while (p < textEnd)
    {
        ensure_line();
        RenderLine* line = &g_lines[g_curLine];

        // If the current line is empty, skip pure-whitespace chunks (newlines/indentation
        // between block-level tags) to avoid extra blank lines
        if (line->spanCount == 0 && !line->isHR && !line->isImage)
        {
            bool allSpace = true;
            for (const char* q = p; q < textEnd; q++)
            {
                if (*q != ' ' && *q != '\t' && *q != '\n' && *q != '\r')
                { allSpace = false; break; }
            }
            if (allSpace) return;
        }

        // Build one chunk into spanBuf (UTF-8 boundary safe, entities decoded as a whole)
        char spanBuf[SPAN_TEXT_LEN];
        int len = 0;
        while (p < textEnd && len < SPAN_TEXT_LEN - 1) {
            if (*p == '&') {
                const char* before = p;
                u32 ch = decode_entity(&p);
                if (ch == 0 || ch > 0x10FFFF) ch = 0xFFFD;
                int enc = (ch < 0x80) ? 1 : (ch < 0x800) ? 2 :
                          (ch < 0x10000) ? 3 : 4;
                if (len + enc > SPAN_TEXT_LEN - 1) { p = before; break; }
                if (ch < 0x80) {
                    spanBuf[len++] = (char)ch;
                } else if (ch < 0x800) {
                    spanBuf[len++] = (char)(0xC0 | (ch >> 6));
                    spanBuf[len++] = (char)(0x80 | (ch & 0x3F));
                } else if (ch < 0x10000) {
                    spanBuf[len++] = (char)(0xE0 | (ch >> 12));
                    spanBuf[len++] = (char)(0x80 | ((ch >> 6) & 0x3F));
                    spanBuf[len++] = (char)(0x80 | (ch & 0x3F));
                } else {
                    spanBuf[len++] = (char)(0xF0 | (ch >> 18));
                    spanBuf[len++] = (char)(0x80 | ((ch >> 12) & 0x3F));
                    spanBuf[len++] = (char)(0x80 | ((ch >> 6) & 0x3F));
                    spanBuf[len++] = (char)(0x80 | (ch & 0x3F));
                }
            } else if (*p == '\r') {
                p++;
            } else if (*p == '\n' || *p == '\t') {
                if (len + 1 > SPAN_TEXT_LEN - 1) break;
                spanBuf[len++] = ' ';
                p++;
            } else {
                // Complete UTF-8 character: if it doesn't fit, leave it for the next
                // chunk — never split a CJK character in half
                int cb = 1;
                unsigned char c0 = (unsigned char)*p;
                if      ((c0 & 0xE0) == 0xC0) cb = 2;
                else if ((c0 & 0xF0) == 0xE0) cb = 3;
                else if ((c0 & 0xF8) == 0xF0) cb = 4;
                if (p + cb > textEnd) cb = (int)(textEnd - p);
                if (len + cb > SPAN_TEXT_LEN - 1) break;
                for (int b = 0; b < cb; b++) spanBuf[len++] = p[b];
                p += cb;
            }
        }
        spanBuf[len] = 0;
        if (len == 0) {
            // Should not happen in theory; force progress to prevent an infinite loop
            if (p < textEnd) p++; else break;
            continue;
        }

        // Fill this chunk into the current line character by character. The current
        // line may already hold content from a previous chunk, so it must be filled
        // up before wrapping, otherwise lines would alternate between "full" and
        // "half-full" in a sparse layout.
        float existW = 0;
        for (int si = 0; si < line->spanCount; si++)
            existW += UI_MeasureText(line->spans[si].scale, line->spans[si].text);
        int availW = g_maxWidth - line->indent;

        char run[SPAN_TEXT_LEN];
        int ri = 0;
        int lastSpace = -1;
        int ii = 0;

        // Append run[0..ri) as a span to the current line, and accumulate width
        #define EMIT_RUN() do { \
            if (ri > 0 && line->spanCount < MAX_SPANS) { \
                run[ri] = 0; \
                Span* _sp = &line->spans[line->spanCount++]; \
                strncpy(_sp->text, run, SPAN_TEXT_LEN - 1); \
                _sp->text[SPAN_TEXT_LEN-1] = 0; \
                _sp->color = color; _sp->scale = scale; \
                _sp->underline = underline; _sp->bold = bold; \
                existW += UI_MeasureText(scale, run); \
            } \
        } while(0)

        while (ii < len)
        {
            int cb = 1;
            unsigned char c0 = (unsigned char)spanBuf[ii];
            if      ((c0 & 0xE0) == 0xC0) cb = 2;
            else if ((c0 & 0xF0) == 0xE0) cb = 3;
            else if ((c0 & 0xF8) == 0xF0) cb = 4;
            if (ii + cb > len) cb = len - ii;

            // Try adding the current character to run
            for (int b = 0; b < cb; b++) run[ri + b] = spanBuf[ii + b];
            int newRi = ri + cb;
            run[newRi] = 0;
            float runW = UI_MeasureText(scale, run);

            if (existW + runW > availW && (ri > 0 || existW > 0))
            {
                // Doesn't fit on the current line: emit the part that does fit first
                int cut = ri;
                int carryStart = ri;
                if (lastSpace > 0) { cut = lastSpace; carryStart = lastSpace; }

                // Important: copy out the overflowing tail (including the current
                // character) first — don't set run[cut]=0 first, or it would
                // overwrite the tail's first byte and the carried-over text would
                // become an empty string and lose characters.
                char tail[SPAN_TEXT_LEN];
                int carryLen = newRi - carryStart;
                memcpy(tail, run + carryStart, carryLen);

                run[cut] = 0;
                ri = cut;
                EMIT_RUN();

                new_line();
                line = &g_lines[g_curLine];
                existW = 0;

                // Carry the whole tail to the start of the new line, stripping leading spaces
                int sk = 0;
                while (sk < carryLen && tail[sk] == ' ') sk++;
                carryLen -= sk;
                memcpy(run, tail + sk, carryLen);
                run[carryLen] = 0;
                ri = carryLen;
                lastSpace = -1;
                for (int k = 0; k + 1 < ri; ) {
                    int cl = 1;
                    unsigned char rc = (unsigned char)run[k];
                    if      ((rc & 0xE0) == 0xC0) cl = 2;
                    else if ((rc & 0xF0) == 0xE0) cl = 3;
                    else if ((rc & 0xF8) == 0xF0) cl = 4;
                    if (cl == 1 && run[k] == ' ') lastSpace = k + 1;
                    k += cl;
                }
            }
            else
            {
                ri = newRi;
                if (cb == 1 && spanBuf[ii] == ' ') lastSpace = ri;
            }
            ii += cb;
        }
        EMIT_RUN();
        #undef EMIT_RUN
    }
}

// Add a horizontal-rule line
static void add_hr_line(void) {
    new_line();
    ensure_line();
    g_lines[g_curLine].isHR = 1;
    new_line();
}

// Add an image line (always shown as a text placeholder, images are never downloaded)
static void add_image_line(const char* src) {
    new_line();
    ensure_line();
    RenderLine* line = &g_lines[g_curLine];
    line->isImage = 1;
    line->imgType = IMG_PLACEHOLDER;
    line->imgWidth = 0;
    line->imgHeight = 0;
    line->imgCid[0] = 0;

    if (src && src[0]) {
        // External web images (starting with http/https) show a different placeholder text
        if (strncasecmp(src, "http://", 7) == 0 ||
            strncasecmp(src, "https://", 8) == 0) {
            line->imgType = IMG_EXTERNAL;
        }
        // CID inline images and other cases all show [Image]
    }
    new_line();
}

// ========== Tag parsing ==========

// Extract an attribute value from a tag (e.g. href="..."), store it in buf
static void get_attr(const char* tag, const char* attrName, char* buf, int bufSize) {
    const char* p = strstr(tag, attrName);
    if (!p) { buf[0] = 0; return; }
    p += strlen(attrName);
    while (*p == ' ' || *p == '=') p++;
    char quote = 0;
    if (*p == '"' || *p == '\'') { quote = *p; p++; }
    int i = 0;
    while (*p && i < bufSize - 1) {
        if (quote) {
            if (*p == quote) break;
        } else {
            if (*p == ' ' || *p == '>' || *p == '/') break;
        }
        buf[i++] = *p++;
    }
    buf[i] = 0;
}

// Parse an opening tag
static void handle_open_tag(const char* tag, int tagLen) {
    char tagName[32];
    int i = 0;
    // Skip whitespace before the tag name
    const char* p = tag;
    while (*p == ' ') p++;
    while (*p && *p != ' ' && *p != '/' && *p != '>' && i < 31) {
        tagName[i++] = tolower((unsigned char)*p++);
    }
    tagName[i] = 0;

    // Skip script/style/head content
    if (strcmp(tagName, "script") == 0 || strcmp(tagName, "style") == 0 ||
        strcmp(tagName, "head") == 0) {
        g_skipContent = true;
        g_skipDepth++;
        return;
    }

    // Self-closing tag
    bool selfClose = (tag[tagLen - 1] == '/');

    if (strcmp(tagName, "br") == 0) {
        new_line();
        return;
    }
    if (strcmp(tagName, "hr") == 0) {
        add_hr_line();
        return;
    }
    if (strcmp(tagName, "img") == 0) {
        char srcVal[256];
        get_attr(tag, "src", srcVal, sizeof(srcVal));
        add_image_line(srcVal);
        return;
    }

    // Paragraph-type tags
    if (strcmp(tagName, "p") == 0 || strcmp(tagName, "div") == 0 ||
        strcmp(tagName, "blockquote") == 0 || strcmp(tagName, "pre") == 0 ||
        strcmp(tagName, "table") == 0 || strcmp(tagName, "tr") == 0) {
        new_line();
        push_style();
        if (strcmp(tagName, "blockquote") == 0) {
            cur_style()->indent += 20;
            cur_style()->color = HTML_COLOR_GRAY;
        }
        // Parse the align attribute
        char alignVal[32];
        get_attr(tag, "align", alignVal, sizeof(alignVal));
        if (strcasecmp(alignVal, "center") == 0) cur_style()->align = HTML_ALIGN_CENTER;
        else if (strcasecmp(alignVal, "right") == 0) cur_style()->align = HTML_ALIGN_RIGHT;
        // Parse text-align from the style attribute
        char styleVal[256];
        get_attr(tag, "style", styleVal, sizeof(styleVal));
        if (styleVal[0]) {
            int a = extract_style_align(styleVal);
            if (a >= 0) cur_style()->align = a;
            const char* c = extract_style_color(styleVal);
            if (c) cur_style()->color = parse_color(c);
        }
        return;
    }

    // Headings
    if (strlen(tagName) == 2 && tagName[0] == 'h' && tagName[1] >= '1' && tagName[1] <= '3') {
        new_line();
        push_style();
        int level = tagName[1] - '0';
        cur_style()->scale = g_baseScale + (3 - level) * 0.12f; // h1=0.69, h2=0.57, h3=0.45+0.12
        cur_style()->bold = 1;
        g_lines[g_curLine].spacing = 6.0f;
        return;
    }
    if (strlen(tagName) == 2 && tagName[0] == 'h' && tagName[1] >= '4' && tagName[1] <= '6') {
        new_line();
        push_style();
        cur_style()->bold = 1;
        return;
    }

    // Bold
    if (strcmp(tagName, "b") == 0 || strcmp(tagName, "strong") == 0) {
        push_style();
        cur_style()->bold = 1;
        return;
    }

    // Italic (not supported on 3DS, only pushed to keep nesting balanced)
    if (strcmp(tagName, "i") == 0 || strcmp(tagName, "em") == 0) {
        push_style();
        return;
    }

    // Underline
    if (strcmp(tagName, "u") == 0 || strcmp(tagName, "ins") == 0) {
        push_style();
        cur_style()->underline = 1;
        return;
    }

    // Strikethrough (not supported, pushed to keep nesting balanced)
    if (strcmp(tagName, "s") == 0 || strcmp(tagName, "strike") == 0 ||
        strcmp(tagName, "del") == 0) {
        push_style();
        return;
    }

    // Links
    if (strcmp(tagName, "a") == 0) {
        push_style();
        cur_style()->color = HTML_COLOR_LINK;
        cur_style()->underline = 1;
        return;
    }

    // font tag
    if (strcmp(tagName, "font") == 0) {
        push_style();
        char colorVal[32];
        get_attr(tag, "color", colorVal, sizeof(colorVal));
        if (colorVal[0]) cur_style()->color = parse_color(colorVal);
        return;
    }

    // span tag
    if (strcmp(tagName, "span") == 0) {
        push_style();
        char styleVal[256];
        get_attr(tag, "style", styleVal, sizeof(styleVal));
        if (styleVal[0]) {
            const char* c = extract_style_color(styleVal);
            if (c) cur_style()->color = parse_color(c);
            int a = extract_style_align(styleVal);
            if (a >= 0) cur_style()->align = a;
        }
        char colorVal[32];
        get_attr(tag, "color", colorVal, sizeof(colorVal));
        if (colorVal[0]) cur_style()->color = parse_color(colorVal);
        return;
    }

    // Lists
    if (strcmp(tagName, "ul") == 0 || strcmp(tagName, "ol") == 0) {
        new_line();
        if (g_listDepth < MAX_LIST_DEPTH) {
            g_listOrdered[g_listDepth] = (strcmp(tagName, "ol") == 0) ? 1 : 0;
            g_listCounters[g_listDepth] = 0;
            g_listDepth++;
        }
        push_style();
        cur_style()->indent += 16;
        return;
    }

    if (strcmp(tagName, "li") == 0) {
        new_line();
        // Add the bullet/number
        char bullet[16];
        if (g_listDepth > 0 && g_listOrdered[g_listDepth - 1]) {
            g_listCounters[g_listDepth - 1]++;
            snprintf(bullet, sizeof(bullet), "%d. ", g_listCounters[g_listDepth - 1]);
        } else {
            strcpy(bullet, "\xe2\x80\xa2 "); // •
        }
        StyleFrame* st = cur_style();
        add_span(bullet, bullet + strlen(bullet), st->color, st->scale, 0, 0);
        return;
    }

    // Other tags: body, html, td, th, dd, dt, section, article, header, footer, nav, etc.
    // Push to keep nesting balanced
    push_style();
}

// Parse a closing tag
static void handle_close_tag(const char* tag) {
    char tagName[32];
    int i = 0;
    const char* p = tag;
    while (*p == ' ') p++;
    while (*p && *p != ' ' && *p != '>' && i < 31) {
        tagName[i++] = tolower((unsigned char)*p++);
    }
    tagName[i] = 0;

    // End of script/style/head
    if (strcmp(tagName, "script") == 0 || strcmp(tagName, "style") == 0 ||
        strcmp(tagName, "head") == 0) {
        if (g_skipDepth > 0) g_skipDepth--;
        if (g_skipDepth == 0) g_skipContent = false;
        return;
    }

    if (strcmp(tagName, "p") == 0 || strcmp(tagName, "div") == 0 ||
        strcmp(tagName, "blockquote") == 0 || strcmp(tagName, "pre") == 0 ||
        strcmp(tagName, "table") == 0 || strcmp(tagName, "tr") == 0 ||
        strcmp(tagName, "b") == 0 || strcmp(tagName, "strong") == 0 ||
        strcmp(tagName, "i") == 0 || strcmp(tagName, "em") == 0 ||
        strcmp(tagName, "u") == 0 || strcmp(tagName, "ins") == 0 ||
        strcmp(tagName, "s") == 0 || strcmp(tagName, "strike") == 0 ||
        strcmp(tagName, "del") == 0 || strcmp(tagName, "a") == 0 ||
        strcmp(tagName, "font") == 0 || strcmp(tagName, "span") == 0 ||
        strcmp(tagName, "ul") == 0 || strcmp(tagName, "ol") == 0 ||
        strcmp(tagName, "li") == 0 || strcmp(tagName, "td") == 0 ||
        strcmp(tagName, "th") == 0 || strcmp(tagName, "dd") == 0 ||
        strcmp(tagName, "dt") == 0 || strcmp(tagName, "section") == 0 ||
        strcmp(tagName, "article") == 0 || strcmp(tagName, "header") == 0 ||
        strcmp(tagName, "footer") == 0 || strcmp(tagName, "nav") == 0 ||
        strcmp(tagName, "main") == 0 || strcmp(tagName, "aside") == 0 ||
        strcmp(tagName, "address") == 0 || strcmp(tagName, "figure") == 0 ||
        strcmp(tagName, "figcaption") == 0 || strcmp(tagName, "details") == 0 ||
        strcmp(tagName, "summary") == 0) {
        pop_style();
        if (strcmp(tagName, "p") == 0 || strcmp(tagName, "div") == 0 ||
            strcmp(tagName, "blockquote") == 0 || strcmp(tagName, "li") == 0 ||
            strcmp(tagName, "tr") == 0) {
            new_line();
        }
        if (strcmp(tagName, "ul") == 0 || strcmp(tagName, "ol") == 0) {
            if (g_listDepth > 0) g_listDepth--;
            new_line();
        }
        return;
    }

    // h1-h6
    if (strlen(tagName) == 2 && tagName[0] == 'h' && tagName[1] >= '1' && tagName[1] <= '6') {
        pop_style();
        new_line();
        return;
    }

    // br/hr/img are self-closing or have no end tag, ignore
}

// ========== Public interface ==========

void HtmlRender_SetEmailContext(const char* email, unsigned int uid) {
    (void)email;
    (void)uid;
    // Images are no longer downloaded/cached, no mapping table to load
}

void HtmlRender_FreeTextures(void) {
    // No texture cache to free
}

void HtmlRender_Clear(void) {
    memset(g_lines, 0, sizeof(g_lines));
    g_lineCount = 0;
    g_curLine = 0;
    g_styleDepth = 0;
    g_listDepth = 0;
    g_skipContent = false;
    g_skipDepth = 0;
}

int HtmlRender_Parse(const char* html, int htmlLen, int maxWidth, float baseScale) {
    HtmlRender_Clear();
    if (!html || htmlLen <= 0) return 0;

    g_maxWidth = maxWidth;
    g_baseScale = baseScale;

    // Initialize the default style
    g_styleStack[0].color = HTML_COLOR_BLACK;
    g_styleStack[0].scale = baseScale;
    g_styleStack[0].underline = 0;
    g_styleStack[0].bold = 0;
    g_styleStack[0].align = HTML_ALIGN_LEFT;
    g_styleStack[0].indent = 0;
    g_styleDepth = 1;

    const char* p = html;
    const char* end = html + htmlLen;

    while (p < end) {
        if (g_skipContent) {
            // Look for the closing tag
            if (*p == '<') {
                const char* close = p + 1;
                if (*close == '/') {
                    // Check whether this is the end of script/style/head
                    char tagBuf[32];
                    int ti = 0;
                    const char* tp = close + 1;
                    while (*tp == ' ') tp++;
                    while (*tp && *tp != ' ' && *tp != '>' && ti < 31)
                        tagBuf[ti++] = tolower((unsigned char)*tp++);
                    tagBuf[ti] = 0;
                    if (strcmp(tagBuf, "script") == 0 || strcmp(tagBuf, "style") == 0 ||
                        strcmp(tagBuf, "head") == 0) {
                        if (g_skipDepth > 0) g_skipDepth--;
                        if (g_skipDepth == 0) g_skipContent = false;
                        p = strchr(p, '>');
                        if (p) p++; else break;
                        continue;
                    }
                }
            }
            p++;
            continue;
        }

        if (*p == '<') {
            // Parse the tag
            const char* tagStart = p + 1;
            const char* tagEnd = strchr(p, '>');
            if (!tagEnd) break;
            int tagLen = (int)(tagEnd - tagStart);

            if (tagLen > 0) {
                if (*tagStart == '/') {
                    // Closing tag
                    handle_close_tag(tagStart + 1);
                } else if (*tagStart == '!') {
                    // Comment or DOCTYPE, skip
                } else {
                    // Opening tag
                    // Handle self-closing
                    bool selfClose = (tagLen > 0 && tagStart[tagLen - 1] == '/');
                    handle_open_tag(tagStart, tagLen);
                    // Self-closing tags need their style popped (e.g. <br/> is already
                    // handled internally); for other self-closing tags (e.g. <input/>), pop
                    if (selfClose && g_styleDepth > 1) {
                        // Check whether this is a self-closing tag we already handled
                        // br/hr/img are handled in handle_open_tag and don't push_style
                        // Other self-closing tags would pop once
                        // Simple handling: don't pop, since we don't push for most self-closing tags
                    }
                }
            }
            p = tagEnd + 1;
        } else {
            // Text content: collect up to the next '<'
            const char* textStart = p;
            while (p < end && *p != '<') p++;
            if (p > textStart) {
                StyleFrame* st = cur_style();
                add_span(textStart, p, st->color, st->scale, st->underline, st->bold);
            }
        }
    }

    // Ensure the last line is counted
    if (g_lineCount == 0) g_lineCount = 1;
    return g_lineCount;
}

int HtmlRender_GetTotalLines(void) {
    return g_lineCount;
}

void HtmlRender_Render(int startX, int startY, int maxWidth, int maxHeight,
                       int scrollLine, float lineHeight, int* outTotalLines) {
    if (outTotalLines) *outTotalLines = g_lineCount;

    int visibleLines = (int)(maxHeight / lineHeight);
    int y = startY;

    for (int i = scrollLine; i < g_lineCount && y < startY + maxHeight; i++) {
        RenderLine* line = &g_lines[i];
        int x = startX + line->indent;

        if (line->isHR) {
            // Horizontal rule
            int hrW = maxWidth - line->indent - 20;
            C2D_DrawRectSolid(x + 10, y + lineHeight / 2, 0.5f, hrW, 1,
                              C2D_Color32(0xBD, 0xBD, 0xBD, 0xFF));
            y += (int)lineHeight;
            continue;
        }

        if (line->isImage) {
            // Images are always shown as a text placeholder, never downloaded or rendered
            const char* txt = (line->imgType == IMG_EXTERNAL) ? "[External image]" : "[Image]";
            float pw = UI_MeasureText(0.45f, txt);
            int px = x + (maxWidth - line->indent - (int)pw) / 2;
            UI_DrawText(px, y + 2, 0.45f, HTML_COLOR_GRAY, txt);
            y += (int)lineHeight;
            continue;
        }

        if (line->spanCount == 0) {
            // Blank line
            y += (int)lineHeight;
            continue;
        }

        // Compute the total line width (for alignment)
        float totalW = 0;
        for (int s = 0; s < line->spanCount; s++) {
            totalW += UI_MeasureText(line->spans[s].scale, line->spans[s].text);
        }

        int drawX = x;
        if (line->align == HTML_ALIGN_CENTER) {
            drawX = x + (int)((maxWidth - line->indent - totalW) / 2);
        } else if (line->align == HTML_ALIGN_RIGHT) {
            drawX = x + (int)(maxWidth - line->indent - totalW);
        }

        // Draw each span
        for (int s = 0; s < line->spanCount; s++) {
            Span* sp = &line->spans[s];
            float sx = (float)drawX;
            float sy = (float)y;

            // Bold simulation: draw multiple offset passes
            if (sp->bold) {
                UI_DrawTextDepth(sx, sy, 0.5f, sp->scale, sp->color, sp->text);
                UI_DrawTextDepth(sx + 0.5f, sy, 0.5f, sp->scale, sp->color, sp->text);
            } else {
                UI_DrawTextDepth(sx, sy, 0.5f, sp->scale, sp->color, sp->text);
            }

            // Underline
            if (sp->underline) {
                float w = UI_MeasureText(sp->scale, sp->text);
                C2D_DrawRectSolid(sx, sy + sp->scale * 24.0f - 2, 0.5f,
                                  w, 1, sp->color);
            }

            drawX += (int)UI_MeasureText(sp->scale, sp->text);
        }

        y += (int)(lineHeight + line->spacing);
    }
}
