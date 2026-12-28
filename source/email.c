// email.c - Email data
#include "email.h"
#include <time.h>
#include <stdio.h>

// Format a display date based on the email's time
// Today: HH:MM (24-hour, two digits)
// Same year, different day: M/D
// Different year: M/D/YYYY
void Email_FormatDate(int year, int month, int day, int hour, int minute,
                      char* out, int outSize)
{
    if (year <= 0 || month <= 0 || day <= 0)
    {
        snprintf(out, outSize, "Unknown time");
        return;
    }

    // "Today" is judged using Beijing time (UTC+8), matching the date stored in the .hdr file
    time_t now = time(NULL) + 8 * 3600;
    struct tm* lt = gmtime(&now);
    int curYear = lt ? lt->tm_year + 1900 : 0;
    int curMonth = lt ? lt->tm_mon + 1 : 0;
    int curDay = lt ? lt->tm_mday : 0;

    if (year == curYear && month == curMonth && day == curDay)
        snprintf(out, outSize, "%02d:%02d", hour, minute);
    else if (year == curYear)
        snprintf(out, outSize, "%d/%d", month, day);
    else
        snprintf(out, outSize, "%d/%d/%d", month, day, year);
}

void Email_Init(void)
{
    g_app.emailCount = 0;
    g_app.selectedEmail = -1;
    g_app.selectedFilter = -1;
    g_app.sentCount = 0;
}

void Email_AddSampleData(void)
{
    // Sample email data (30 emails, spread across 3 accounts)
    static const struct {
        int account;
        const char* sender;
        const char* subject;
        const char* body;
        const char* date;
        bool unread;
        bool hasAtt;
    } samples[] = {
        {0, "GitHub", "Repository security alert",
         "We found a potential security issue in one of your repositories.\n\nPlease review your security settings and enable two-factor authentication if you haven't already.\n\n— GitHub Security Team",
         "10:30", true, false},
        {0, "Nintendo", "Your 3DS eShop receipt",
         "Thanks for your purchase!\n\nYou successfully purchased:\n- Pokemon Ultra Sun\n\nYour game is now available to download.\n\n— Nintendo eShop",
         "Yesterday", true, true},
        {0, "Alex", "Hang out this weekend?",
         "Hey!\n\nFree this Saturday? I got the new Mario Kart DLC, we could play online together.\n\nLet me know!",
         "Yesterday", false, false},
        {0, "Tech Weekly", "This week in tech - 3DS homebrew",
         "This week's highlights:\n\n1. Citro2D new release\n2. Big homebrew browser update\n3. 3DS online services community revival\n\nSubscribe for more weekly news!",
         "Mon", false, false},
        {0, "Dev Team", "Custom keyboard done!",
         "Congrats on finishing the custom soft keyboard!\n\nYou can now type email addresses with @ and . with no issues at all.\n\nKeyboard supports:\n- Lowercase letters\n- Uppercase letters\n- Symbols and numbers\n\nKeep it up!",
         "Sun", true, false},
        {0, "QQ Mail Team", "Sign-in alert",
         "Your QQ Mail account signed in on a new device today at 09:15.\n\nLocation: Beijing\nDevice: 3DS Mail Client\n\nIf this wasn't you, please change your password right away.",
         "09:15", true, false},
        {0, "Sam", "Party photos",
         "I sorted out the photos from yesterday's party, they're in the attachment!\n\nEveryone had a great time, let's hang out again soon~",
         "Sat", false, true},
        {0, "Steam", "Your wishlist games are on sale",
         "The following games on your wishlist are on sale:\n\n- The Legend of Zelda: Tears of the Kingdom -30%\n- Stardew Valley -50%\n\nSale ends next Monday.",
         "Fri", false, false},
        {0, "Bilibili", "A creator you follow posted",
         "The creator \"3DS Modding Master\" you follow posted a new video:\n\n\"3DS Homebrew Dev Tutorial #5 - Networking\"\n\nCheck it out!",
         "Thu", true, false},
        {0, "Alipay", "Bill reminder",
         "Your monthly bill is ready:\n\nTotal spending: $328.50\n- Dining: $156.00\n- Shopping: $128.50\n- Other: $44.00\n\nPayment due on the 10th of each month.",
         "Wed", false, false},
        {1, "163 Mail", "Mailbox storage alert",
         "Your 163 Mail storage is 65% used.\n\nUsed: 3.25GB / 5GB\n\nWe recommend cleaning up emails you don't need.",
         "08:00", true, false},
        {1, "Boss", "Project progress report",
         "Hi,\n\nPlease send me the project progress report before next Monday, covering:\n1. Work completed this week\n2. Issues encountered\n3. Plans for next week\n\nThanks for your hard work.",
         "Yesterday", true, false},
        {1, "HR Dept", "Pay stub",
         "Your pay stub for July 2026 is ready, please see the attachment.\n\nIf you have questions, contact HR within 3 business days.",
         "8/5", false, true},
        {1, "Coworker Will", "Meeting minutes",
         "This afternoon's meeting minutes:\n\n1. New project kicks off next week\n2. You're in charge of the frontend module\n3. Submit the technical proposal by Friday\n\nSee the attached document for details.",
         "8/4", false, true},
        {1, "SF Express", "Your package was delivered",
         "Your package has been delivered:\n\nTracking #: SF1234567890\nSigned by: You\nTime: Today 14:30\n\nThanks for using SF Express.",
         "8/3", false, false},
        {1, "NetEase Music", "Daily recommendation",
         "Based on your taste, here's today's picks:\n\n1. \"Sunny Day\" - Jay Chou\n2. \"Light Years Away\" - G.E.M.\n3. \"It's the Wind\" - Buyer of chili also uses coupons\n\nOpen the app to discover more great music.",
         "8/2", false, false},
        {1, "JD.com", "Order shipped notice",
         "Your order has shipped:\n\nItem: SanDisk 32GB microSD card\nOrder #: JD2026080112345\nEstimated delivery: Aug 3\n\nCourier: Mr. Zhang 138****5678",
         "8/1", true, false},
        {1, "Meituan Delivery", "Order complete",
         "Your delivery order is complete:\n\nRestaurant: Braised Chicken Rice\nItem: Braised Chicken + Rice\nTotal: $22.00\n\nIf you're happy with it, leave a 5-star review~",
         "7/31", false, false},
        {1, "China Mobile", "Low balance alert",
         "Dear customer, your balance is below $20:\n\nCurrent balance: $12.50\nPlan: $58 Unlimited Plan\n\nPlease top up soon to avoid service suspension.",
         "7/30", false, false},
        {1, "Douban", "Movie recommendations",
         "New releases this week:\n\n\"Interstellar 2\" Douban rating 9.2\n\"Summer Wars\" re-release Douban rating 8.9\n\nTap to see showtimes at nearby theaters.",
         "7/29", true, false},
        {2, "Gmail Team", "Security alert",
         "A new sign-in to your Google Account:\n\nDevice: Nintendo 3DS\nLocation: Beijing, China\nTime: Aug 8, 2026, 10:20 AM\n\nIf this was you, no action is needed.",
         "10:20", true, false},
        {2, "YouTube", "New subscriber",
         "Congratulations! Your channel gained 100 new subscribers this week.\n\nTotal subscribers: 1,247\n\nKeep creating great content!",
         "Yesterday", false, false},
        {2, "Google Play", "App update available",
         "Updates available for 3 apps:\n\n- Chrome (126.0.6478.71)\n- Gmail (2026.08.04)\n- YouTube (19.05.36)\n\nTap to update.",
         "Mon", false, false},
        {2, "Amazon", "Your order has shipped",
         "Your order has shipped:\n\nItem: USB-C Charging Cable\nOrder: #112-3456789\nEstimated delivery: Aug 10\n\nTrack your package in the Amazon app.",
         "Sun", false, false},
        {2, "GitHub", "Pull request merged",
         "Your pull request #42 has been merged:\n\nRepository: 3ds-mail-client\nTitle: Add custom soft keyboard\nMerged by: @maintainer\n\nGreat work!",
         "Sat", true, false},
        {2, "Stack Overflow", "New answer to your question",
         "Your question \"How to render CJK text with citro2d?\" has a new answer:\n\n\"You need to use BCFNT fonts generated with mkbcfnt...\"\n\nView the full answer on Stack Overflow.",
         "Fri", false, false},
        {2, "Twitter", "Verify your email",
         "Please verify your email address to complete your Twitter account setup.\n\nClick the link below to verify:\nverify.twitter.com/abc123",
         "Thu", false, false},
        {2, "Dropbox", "Storage almost full",
         "Your Dropbox is 90% full:\n\n2.7 GB of 3 GB used\n\nUpgrade to Dropbox Plus for 2 TB of storage.",
         "Wed", true, false},
        {2, "Spotify", "Your weekly mix is ready",
         "Your Discover Weekly playlist is ready!\n\nFeaturing artists like:\n- Kenshi Yonezu\n- YOASOBI\n- Official HIGE DANdism\n\nListen now on Spotify.",
         "Tue", false, false},
        {2, "Reddit", "Top posts from r/3dshacks",
         "Today's top posts:\n\n1. [Release] New FTP client for 3DS\n2. [Tutorial] Installing custom themes\n3. [Discussion] Best homebrew apps 2026\n\nJoin the discussion!",
         "8/6", false, false},
    };

    int count = sizeof(samples) / sizeof(samples[0]);
    for (int i = 0; i < count && i < MAX_EMAILS; i++)
    {
        Email* e = &g_app.emails[i];
        e->id = i + 1;
        e->accountIndex = samples[i].account;
        strncpy(e->sender, samples[i].sender, sizeof(e->sender) - 1);
        strncpy(e->subject, samples[i].subject, sizeof(e->subject) - 1);
        strncpy(e->body, samples[i].body, sizeof(e->body) - 1);
        strncpy(e->date, samples[i].date, sizeof(e->date) - 1);
        e->unread = samples[i].unread;
        e->hasAttachment = samples[i].hasAtt;
    }

    g_app.emailCount = count;
}

void Email_MarkAsRead(int index)
{
    if (index >= 0 && index < g_app.emailCount)
    {
        g_app.emails[index].unread = false;
    }
}

int Email_GetFilteredCount(int filter)
{
    int count = 0;
    for (int i = 0; i < g_app.emailCount; i++)
    {
        if (filter < 0 || g_app.emails[i].accountIndex == filter)
            count++;
    }
    return count;
}
