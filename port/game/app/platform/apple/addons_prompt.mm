// The HD packs' messages as the app starts, before they load: the first start without them (each offered once), and a
// newer pack that goes with this version of the app (core/pack/addons.h addon_news). Both open the packs' pages on
// GameBanana and install what was downloaded; the Add-ons tab does the same later (mac_app.mm runAddonAction).
#include "platform/apple/addons_prompt.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "core/pack/addons.h"
#include "platform/apple/mac_app.h"

// The message's own picture to a file, not shown (SM64DS_PROMPT_SHOT, test runs): answered Not Now
static bool prompt_shot(NSAlert *al) {
    const char *path = std::getenv("SM64DS_PROMPT_SHOT");
    if (!path) return false;
    [al layout];
    NSView *v = al.window.contentView;
    NSBitmapImageRep *rep = [v bitmapImageRepForCachingDisplayInRect:v.bounds];
    [v cacheDisplayInRect:v.bounds toBitmapImageRep:rep];
    [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(path) atomically:YES];
    std::printf("prompt: %s\n%s\n", al.messageText.UTF8String, al.informativeText.UTF8String);
    return true;
}

static void install_downloaded() {
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.message = L("Choose the downloaded packs (.zip)");
    panel.allowedContentTypes = @[UTTypeZIP, UTTypeFolder];
    panel.canChooseDirectories = YES;
    panel.allowsMultipleSelection = YES;
    panel.directoryURL = [[NSFileManager defaultManager] URLsForDirectory:NSDownloadsDirectory inDomains:NSUserDomainMask].firstObject;
    if ([panel runModal] != NSModalResponseOK) return;
    int ok = 0;
    std::string failed;
    for (NSURL *u in panel.URLs) {
        std::string id;
        AddonKind kind = AddonKind::textures;
        const std::string why = addon_install(u.path.fileSystemRepresentation, &id, &kind);
        if (why.empty()) { addon_set_active(id, kind); ++ok; }
        else if (failed.empty()) failed = why;
    }
    if (ok) addon_refresh();
    NSAlert *done = [[NSAlert alloc] init];
    done.messageText = failed.empty() ? (ok > 1 ? L("Packs installed") : L("Pack installed")) : L("The pack could not be installed");
    done.informativeText = failed.empty() ? L("It is in use from now on.") : L(failed.c_str());
    [done runModal];
}

// A message about packs: their pages (textures, voices), then the install of what was downloaded, or not now
static void prompt(NSString *title, NSString *text, bool textures, bool voices) {
    [NSApplication sharedApplication];
    NSAlert *al = [[NSAlert alloc] init];
    al.messageText = title;
    al.informativeText = text;
    [al addButtonWithTitle:L("Open GameBanana")];
    [al addButtonWithTitle:L("Install Downloaded Packs…")];
    [al addButtonWithTitle:L("Not Now")];
    if (prompt_shot(al)) return;
    NSModalResponse r = [al runModal];
    if (r == NSAlertFirstButtonReturn) {   // the download pages in the web browser, then a wait for the downloads
        const std::string t = addon_page(AddonKind::textures), v = addon_page(AddonKind::voices);
        if (textures) [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@(t.c_str())]];
        if (voices && (!textures || v != t)) [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@(v.c_str())]];
        NSAlert *wait = [[NSAlert alloc] init];
        wait.messageText = L("When the downloads have finished");
        wait.informativeText = L("Choose the downloaded .zip files to install them. You can also do it later from the menu: Add-ons -> Install pack.");
        [wait addButtonWithTitle:L("Install Downloaded Packs…")];
        [wait addButtonWithTitle:L("Later")];
        r = [wait runModal] == NSAlertFirstButtonReturn ? NSAlertSecondButtonReturn : NSAlertThirdButtonReturn;
    }
    if (r == NSAlertSecondButtonReturn) install_downloaded();
}

// First start without the HD packs: one prompt recommending both, once each; Add-ons later
static void offer_missing() {
    NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
    const bool want_tex = addon_packs().empty() && addon_textures_label() == "None" && ![d boolForKey:@"SM64DS.packOffered"];
    const bool want_voi = addon_packs(AddonKind::voices).empty() && addon_voices_dir().empty() && ![d boolForKey:@"SM64DS.voicesOffered"];
    if (!want_tex && !want_voi) return;
    if (want_tex) [d setBool:YES forKey:@"SM64DS.packOffered"];
    if (want_voi) [d setBool:YES forKey:@"SM64DS.voicesOffered"];
    NSString *title = want_tex && want_voi ? L("Get the HD packs (recommended)")
                   : want_tex ? L("Get the HD Texture Pack (recommended)") : L("Get the HD Voice Pack (recommended)");
    NSString *text = want_tex && want_voi
        ? L("SM64DS DX looks and sounds its best with two free add-ons: the HD Texture Pack (redrawn textures, menus and lettering) and the HD Voice Pack (every voice clip at full quality). Download them from GameBanana, then install the .zip files here, or later from the menu: Add-ons.")
        : want_tex ? L("SM64DS DX looks its best with the free HD Texture Pack: redrawn textures, menus and lettering. Download it from GameBanana, then install the .zip here, or later from the menu: Add-ons.")
                   : L("The free HD Voice Pack plays every voice clip at full quality. Download it from GameBanana, then install the .zip here, or later from the menu: Add-ons.");
    prompt(title, text, want_tex, want_voi);
}

// A pack in use older than the one this version of the app goes with: what the newer one brings
static void offer_newer() {
    const PackUpdate t = addon_news(AddonKind::textures), v = addon_news(AddonKind::voices);
    const bool tex = addon_news_due(AddonKind::textures, t), voi = addon_news_due(AddonKind::voices, v);
    if (!tex && !voi) return;
    if (tex) addon_news_told(AddonKind::textures, t);
    if (voi) addon_news_told(AddonKind::voices, v);
    const bool needed = (tex && t.needed) || (voi && v.needed);
    NSString *title = tex && voi ? L("There are newer HD packs for this version") : tex ? L("There is a newer HD Texture Pack for this version")
                                                                                        : L("There is a newer HD Voice Pack for this version");
    NSMutableString *text = [NSMutableString stringWithString:needed ? L("This version of SM64DS DX needs it to look and sound right. What it brings:")
                                                                     : L("The game plays without it, but it goes with what is new in this version:")];
    for (const PackUpdate *u : {tex ? &t : nullptr, voi ? &v : nullptr})
        if (u)
            for (const char *w : u->what) [text appendFormat:@"\n\n%@", L(w)];
    [text appendFormat:@"\n\n%@", L("Download it from GameBanana, then install the .zip here, or later from the menu: Add-ons.")];
    prompt(title, text, tex, voi);
}

void offer_packs() {
    offer_missing();
    offer_newer();
}
