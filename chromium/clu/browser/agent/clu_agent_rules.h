// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_RULES_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_RULES_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/function_ref.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "url/gurl.h"

// The rules of "Let agents use Rio" (beta.agentControl). Pure, so clu_unittests covers them.
namespace clu {

// The switch, global and off by default (L0 registers it in clu_settings_registry.h as kBetaAgentControlKey).
inline constexpr char kAgentControlSettingKey[] = "beta.agentControl";

// The socket's name inside ~/Library/Application Support/Rio. Never a TCP port: only the same user reaches it.
inline constexpr char kAgentSocketName[] = "agent.sock";

// Caps on what an agent may send: one request line, a fill value, a ref, a client name.
inline constexpr size_t kAgentMaxLineBytes = 64 * 1024;
inline constexpr size_t kAgentMaxFillChars = 4096;
inline constexpr size_t kAgentMaxClientChars = 40;
// The Library keeps this many entries per session and this many sessions.
inline constexpr size_t kAgentMaxLogEntries = 500;
inline constexpr size_t kAgentMaxSessions = 20;

// Why an action waits for a click, as state's agent.holds[tab].paused names it.
// kUpload and kDownload always wait: the person allows the files themselves. kHandoff is the agent asking the person to
// do something.
enum class AgentPause { kNone, kPurchase, kSignIn, kBank, kUpload, kDownload, kHandoff };
std::string_view AgentPauseName(AgentPause pause);

// What a page shows, as the snapshot script reports it.
struct AgentPageFacts {
  AgentPageFacts();
  AgentPageFacts(const AgentPageFacts&);
  AgentPageFacts& operator=(const AgentPageFacts&);
  ~AgentPageFacts();

  bool password_field = false;
  bool payment_field = false;
  // Hosts of the page's iframes: a payment provider's frame (card fields in a cross-origin iframe) is a purchase.
  std::vector<std::string> frame_hosts;
};
// `page` with what one of its frames shows: a password or card field, or a payment provider's frame, counts wherever it is.
void AddAgentFrameFacts(AgentPageFacts& page, const AgentPageFacts& frame);

// What one ref is, as the snapshot script reports it: its label, whether it submits, and its form's fields and action.
struct AgentTargetFacts {
  AgentTargetFacts();
  AgentTargetFacts(const AgentTargetFacts&);
  AgentTargetFacts& operator=(const AgentTargetFacts&);
  ~AgentTargetFacts();

  std::string label;
  bool submit = false;
  bool form_password = false;
  bool form_payment = false;
  // Where submitting posts: the submit button's formaction, else its form's action.
  std::string form_action;
  // A field whose Enter submits its form (an input in a form), and the label of the form's default button.
  bool implicit_submit = false;
  std::string submit_label;
};

// One element's facts as the page scripts report them (factsOf in clu_agent_scripts.cc's kSnapshotScript): [name,
// submit, form has a password field, form has card fields, action, Enter submits, default button's label]. Strings are
// capped. Null for anything else.
std::optional<AgentTargetFacts> AgentTargetFactsFrom(const base::ListValue& facts);

// Purchases (checkout and payment pages, card fields, payment-provider frames), sign-in or password forms and banking
// sites pause.
AgentPause ClassifyAgentPage(const GURL& url, const AgentPageFacts& facts);
// The page's rule, then the target's: a buy, pay, place order, subscribe or checkout label, a form that holds card or
// password fields, or a form that posts to a checkout or sign-in path. `target` is null for an unknown ref.
AgentPause ClassifyAgentAction(const GURL& url, const AgentPageFacts& page, const AgentTargetFacts* target);
// The ref as the action meets it: Enter in a field that submits its form, pressed with any keys held or typed as a new
// line, is that form's submit, labelled as its default button, so it pauses wherever clicking that button would. `key`
// is press's key or type's text.
AgentTargetFacts AgentEffectiveTarget(const AgentTargetFacts& target, std::string_view tool, std::string_view key);

// The keys held down with a click or a key.
inline constexpr int kAgentShift = 1;
inline constexpr int kAgentControl = 2;
inline constexpr int kAgentAlt = 4;
inline constexpr int kAgentMeta = 8;

// One action on a page, from a tool's arguments: click, hover, scroll, fill, type, select, press, drag and upload. All of
// them pass ClassifyAgentStep before anything happens.
struct AgentAction {
  AgentAction();
  AgentAction(const AgentAction&);
  AgentAction& operator=(const AgentAction&);
  ~AgentAction();

  std::string tool;
  // Empty only for a scroll of the page itself.
  std::string ref;
  // fill's and type's text, press's key, select's option, scroll's direction (empty brings the ref into view).
  std::string text;
  // The ref a drag drops on, else it goes `dx`, `dy` pixels.
  std::string to;
  int dx = 0;
  int dy = 0;
  // Empty is the left one.
  std::string button;
  int count = 1;
  int modifiers = 0;
  // Pixels to scroll; 0 for most of a screen.
  int amount = 0;
  bool clear = false;
  // upload's files, as the agent wrote them until the controller resolves them.
  std::vector<std::string> files;
};
// The most characters type takes, and the most files one upload has.
inline constexpr size_t kAgentMaxTypeChars = 2000;
inline constexpr size_t kAgentMaxUploadFiles = 10;
// An action's arguments (CheckAgentArgs passed them), or what is wrong with them.
base::expected<AgentAction, std::string> ParseAgentAction(std::string_view tool, const base::DictValue& args);
// True for the tools ParseAgentAction takes.
bool IsAgentActionTool(std::string_view tool);
// emulate's arguments: another size, light or dark, or the tab's own again. 0 and empty change nothing.
struct AgentView {
  int width = 0;
  int height = 0;
  bool phone = false;
  std::string scheme;
  bool reset = false;
};
inline constexpr int kAgentMinViewSize = 200;
inline constexpr int kAgentMaxViewSize = 4000;
base::expected<AgentView, std::string> ParseAgentView(const base::DictValue& args);
// "390 by 844 as on a phone, dark."
std::string AgentViewText(const AgentView& view);
// Why Rio gives a page no such file, empty when it may be asked for: `path` (full, symlinks resolved) is hidden, in a
// hidden folder, or in a Library, where apps keep keys, cookies and passwords: the user's (its cloud drives aside), the
// Mac's or another user's, by either name of the data volume. `home` is the user's.
std::string AgentUploadProblem(std::string_view path, std::string_view home);
// Why a download from this page waits: the page's own reason when it has one, else kDownload. Never kNone.
AgentPause ClassifyAgentDownload(const GURL& url, const AgentPageFacts& page);
// The files as the card names them: "report.pdf (Documents), photo.png (Desktop)".
std::string AgentFilesText(const std::vector<std::string>& files);
// The longest AgentFilesText a card shows whole: more is refused, so the user never allows a file they can't see.
inline constexpr size_t kAgentMaxFilesText = 260;
// ClassifyAgentAction on every element an action touches: the ref as the action meets it and, for a drag, what it drops
// on. An upload always waits, for the page's own reason when it has one, else kUpload.
AgentPause ClassifyAgentStep(const GURL& url,
                             const AgentPageFacts& page,
                             const AgentAction& action,
                             const AgentTargetFacts* target,
                             const AgentTargetFacts* to);
// A page's dialog: accepting one waits on the pages actions wait on, and when its words buy ("Place this order?").
// Cancelling never waits. `message` is null when Rio couldn't read it, which waits too.
AgentPause ClassifyAgentDialog(const GURL& url, const AgentPageFacts& page, const std::string* message, bool accept);
// What a paused action names on the pause card: click "Place order" (e4) on shop.example, press Enter in "Email" (e2)
// on shop.example, click e7. Enter in a field that submits its form names what it submits: press Enter in "Coupon"
// (e2), which submits "Place order" on shop.example, with "to <host>" when the form posts to another host. Never the
// text a fill would type.
std::string AgentActionText(std::string_view tool,
                            std::string_view ref,
                            std::string_view key,
                            const AgentTargetFacts* target,
                            const GURL& url);
// The same for every action: type in "Message" (e3), choose "Armenia" in "Country" (e2), drag "Card" (e1) to "Done" (e5),
// right-click, scroll down. An upload names its files. Never what a type would type.
std::string AgentActionText(const AgentAction& action,
                            const AgentTargetFacts* target,
                            const AgentTargetFacts* to,
                            const GURL& url);
// True for the hosts of the usual payment providers (Stripe, PayPal, Braintree, Adyen, Square, Klarna, ...).
bool IsPaymentFrameHost(std::string_view host);
// A label that buys: "Buy now", "Pay $49", "Place order", "Subscribe", "Checkout", "Confirm purchase".
bool IsPurchaseLabel(std::string_view label);

// One key as trusted input sends it: DOM key and code names, the Windows key code and the text it types (0 for none).
struct AgentKeyStroke {
  std::string key;
  std::string code;
  int windows_key_code = 0;
  char16_t text = 0;
  // kAgentShift and the like, for a key written with them ("Shift+Tab", "Meta+k").
  int modifiers = 0;
};
// Null for a key IsAgentKey refuses. A key with control, alt or meta held types nothing.
std::optional<AgentKeyStroke> AgentKeyStrokeFor(std::string_view key);
// `text` cut to at most `max_bytes` on a character boundary, so base::Value never gets invalid UTF-8.
std::string TruncateAgentText(std::string_view text, size_t max_bytes);

// One agent call: a JSON-RPC 2.0 line. MCP's tools/call names a tool; the rio tool calls the same names directly.
struct AgentCall {
  AgentCall();
  AgentCall(AgentCall&&);
  AgentCall& operator=(AgentCall&&);
  ~AgentCall();

  base::Value id;  // Null for a notification.
  std::string method;  // "initialize", "tools/list", or a tool: "spaces", "tabs", "open", ...
  base::DictValue args;
};

// ---- read: a page's text -----------------------------------------------------------
// The most text Rio takes from one page, what one answer holds unless the agent asks otherwise and the most it can ask
// for, in characters (UTF-16 units, as the page counts them), and the longest find.
inline constexpr size_t kAgentReadMaxChars = 500000;
inline constexpr size_t kAgentReadDefaultLimit = 20000;
inline constexpr size_t kAgentReadMaxLimit = 100000;
inline constexpr size_t kAgentReadMaxFind = 200;

struct AgentReadArgs {
  size_t offset = 0;
  size_t limit = kAgentReadDefaultLimit;
  // Only the blocks (lines) holding this text, ignoring case. Empty for all of them.
  std::string find;
};
// read's arguments, or what is wrong with them: offset and limit are whole numbers, a limit above the maximum is
// lowered to it, and find is a short string.
base::expected<AgentReadArgs, std::string> ParseAgentReadArgs(const base::DictValue& args);
// The answer to read: `header` (the tab's line), then the page's blocks from `text` that `args` asks for, ending on a
// block's end so no ref or table row is split, then a note when more is left, the offset to go on from, and whether Rio
// stopped reading the page early (`cut`).
std::string AgentReadAnswer(std::string_view header, std::string_view text, bool cut, const AgentReadArgs& args);

// Null for junk: not JSON, not an object, too long, no method.
std::optional<AgentCall> ParseAgentCall(std::string_view line);


// The client's name for the approval sheet and the row label: printable, trimmed, capped; "An agent" for junk.
std::string CleanAgentClientName(std::string_view raw);

// A program's code-signing identity: "team:" with its team ID and signing identifier when a certificate Apple issued
// to that team signs it, else "apple:" and its signing identifier when Apple itself signs it (`apple`: Terminal,
// /bin/zsh), else "cdhash:" and its code directory hash (ad hoc, a team that didn't check out), else empty when it has
// no valid signature.
std::string AgentCodeIdentity(std::string_view team_id,
                              std::string_view signing_id,
                              std::string_view cdhash,
                              bool apple);

// Who is calling, as the kernel reports the connection's process, never as the caller names itself: the bundle path
// of the app that owns the process (AgentPeerAppPath) together with the code identity of the program that speaks
// (AgentCodeIdentity: the connecting process, or the program that ran the rio tool). So two programs run from the
// same Terminal are two identities, and the same program reconnecting is one. A connection the rio tool relays adds
// `process`, the exact process that ran rio ("<pid>.<pidversion>" from its audit token): it shares a grant only with
// connections relayed for that process, never with the program's direct connections or a process that became it by
// exec. With no code identity it is "connection:<n>", which no other connection shares, so it asks again.
std::string AgentCallerIdentity(std::string_view app_path,
                                std::string_view code,
                                std::string_view process,
                                int connection);

// The program an approval is remembered for in a run of Rio: the app that owns the
// process, the program's executable and its code identity (AgentCodeIdentity), so every run of the same program in
// the same app shares it. A program that runs any script or command it is given, a known shell (`shell`,
// IsKnownShell) or code Apple signs ("apple:") outside its own app's bundle (/usr/bin/python3, osascript), adds
// `process` ("<pid>.<pidversion>", AgentCallerIdentity): its Allow lasts for that process only, so a script it runs
// later never inherits it. Empty when the code identity or the executable couldn't be read, or for such a program
// with no process: such a caller is remembered for nothing and asks again.
std::string AgentCallerProgram(std::string_view app_path,
                               std::string_view exe_path,
                               std::string_view code,
                               std::string_view process,
                               bool shell);

// Who the approval sheet says is asking: the app's name ("Terminal") when the program is the app itself, else the
// program's path in that app ("/tmp/tool in Terminal"), else the path alone; "an unknown program" with neither. The
// name stands alone only for an app a team's Developer ID signs (`code` starts with "team:") installed in
// /Applications, its Utilities or `home`/Applications, or an app Apple signs ("apple:") on the system volume
// (/System/...): any other app shows its full path, and a program with neither signature says so ("..., not
// verified"), since a bundle's name and Info.plist are the caller's to write.
std::string AgentCallerFrom(std::string_view app_path,
                            std::string_view exe_path,
                            std::string_view code,
                            std::string_view home);

// True for a shell's arguments (argv[0] first) that run one command and exit: an option cluster before the first
// operand holds `c` (`zsh -c ...`, `bash -lc ...`, `sh -e -c ...`). False for a script file (`bash ./build.sh`), an
// interactive or login shell with no command (`-zsh`), or arguments that couldn't be read.
bool ShellRunsOneCommand(const std::vector<std::string>& args);

// True for a shell the relay walk may pass, by its code identity, never by its name alone: Apple's own copy in /bin
// (`exe` one of /bin/zsh, /bin/bash, /bin/sh, /bin/dash, /bin/ksh, /bin/csh, /bin/tcsh and `apple`, signed by Apple),
// or another build of zsh, bash, sh, dash, ksh, fish, csh or tcsh with a valid signature (`code`, AgentCodeIdentity,
// not empty) installed where a user's $SHELL comes from: a path /etc/shells lists (`listed`, both with symlinks
// resolved) or Homebrew's keg for that shell (/opt/homebrew or /usr/local, Cellar/<formula>/<version>/bin/<name>).
bool IsKnownShell(std::string_view exe, std::string_view code, bool apple, base::span<const std::string> listed);

// The "<pid>.<pidversion>" a relayed caller's identity is bound to (AgentCallerIdentity), empty for none.
std::string AgentIdentityProcess(std::string_view identity);

// ---- always allow -------------------------------------------------------------
// The profile pref that keeps a profile's always-allowed apps: a list of {teamId, bundleId, name, spaceId}.
inline constexpr char kAgentAlwaysAllowedPref[] = "clu.agent.always_allowed";
// The most rows a run keeps, across profiles.
inline constexpr size_t kAgentMaxAlwaysAllowed = 200;
// The team of an app Apple itself signs: Terminal and Apple's other apps have no Team ID.
inline constexpr char kAgentAppleTeam[] = "apple";

// Who signed an app, as its running code's signature proves it. kNone is anything else: unsigned, ad hoc, a development
// certificate, a signature that doesn't check out.
enum class AgentAppSigner { kNone, kApple, kDeveloperId, kAppStore };

// An app the user can always allow: remembered by its signature's team and its bundle id, never by its path.
struct AgentVerifiedApp {
  std::string team_id;
  std::string bundle_id;
  // The sealed Info.plist's name, for the sheet and Settings.
  std::string name;

  bool operator==(const AgentVerifiedApp&) const = default;
};

// Ten capitals or digits, as Apple issues them.
bool IsAgentTeamId(std::string_view team);
// Letters, digits, dots and hyphens, at most 255: safe inside a code requirement's quotes.
bool IsAgentBundleId(std::string_view id);
// The app `signer` vouches for. Null for kNone, a Developer ID or App Store app with no readable Team ID, or a signing
// identifier that isn't the sealed bundle id. Apple's own apps take kAgentAppleTeam.
std::optional<AgentVerifiedApp> VerifyAgentApp(AgentAppSigner signer,
                                               std::string_view team_id,
                                               std::string_view signing_id,
                                               std::string_view bundle_id,
                                               std::string_view name);
// A saved row's app ({teamId, bundleId, name}). Null for junk.
std::optional<AgentVerifiedApp> AgentAlwaysAppFrom(const base::DictValue& row);
// True when the program that speaks (`exe`, its code identity `code`, AgentCodeIdentity) is the verified app's own
// code, so the app made the request: a program inside the app's bundle (`app_path`), or one a Developer ID or App
// Store app's own team signs (Claude Code that Claude.app runs from its support folder). Anything else the app runs,
// a shell or script in Terminal or Claude Code started from Terminal, is not the app's request and can't use its
// Always allow: any process can have Terminal run a script.
bool AgentAppMadeRequest(const AgentVerifiedApp& app,
                         std::string_view app_path,
                         std::string_view exe,
                         std::string_view code);

// ---- the agent's icon -----------------------------------------------------------
// state.agent's icon: a PNG of at most this many bytes (agentIcon in src/shared/state/agent.ts takes the same), drawn
// at this many pixels square, and the known agents' names whose icons a run of Rio remembers.
inline constexpr size_t kAgentIconMaxBytes = 32 * 1024;
inline constexpr int kAgentIconPixels = 64;
inline constexpr size_t kAgentMaxIcons = 20;

// The bundle ids of the installed app whose icon stands for a known agent, in the order to try, from the cleaned
// client name's first word: claude (Claude, Claude Code, claude-code, claude-ai) the Claude app; codex the Codex app,
// then ChatGPT; chatgpt and openai ChatGPT, then Codex; cursor (cursor-vscode) Cursor. Empty for any other name.
std::vector<std::string_view> AgentAppBundleIds(std::string_view client);
// True when the app with `bundle_id` is the one AgentAppBundleIds names for `client` and the caller's code identity
// (`code`, AgentCodeIdentity) is signed by that agent's own team: only then may the name's icon stand for the caller.
// "Claude Code" from Terminal wears Terminal's icon, never Claude's, and so does a copy of Claude.app someone else
// signed, whatever its bundle id says.
bool IsAgentAppFor(std::string_view client, std::string_view bundle_id, std::string_view code);
// True for PNG bytes (the 8-byte signature) of at most kAgentIconMaxBytes.
bool IsAgentIconPng(base::span<const uint8_t> png);
// "data:image/png;base64,..." for bytes IsAgentIconPng takes, else empty.
std::string AgentIconDataUrl(base::span<const uint8_t> png);
// True for an app's own bundle ("/Applications/Cursor.app"); false for a helper app inside another app's bundle
// ("/Applications/Cursor.app/Contents/Frameworks/Cursor Helper (Plugin).app") or inside a framework (Homebrew's
// python, ".../Python.framework/Versions/3.15/Resources/Python.app"), so the walk goes on to the app that runs it.
bool IsTopLevelAppBundle(std::string_view path);
// What the owner walk (from the connecting process up its parents) makes of one process, whose code is
// at `path` (the bundle for an app's main executable). Only a top-level app above the program that speaks
// (`above_speaker`) owns the request: the speaking program itself, or anything below it, is never its own owner, since
// any process can run an app's main executable as a plain program. Nor does an app process whose launch environment
// (`env`, read only for such an app; null when it can't be read) runs a script in place of the app
// (ELECTRON_RUN_AS_NODE, which VS Code and its forks keep on for their command line tools): an outside process that
// starts the app that way vouches for nothing, and neither do its children.
enum class AgentOwnerStep {
  // Not the owner: the walk goes on to the parent.
  kWalkOn,
  // The owner, when its signature verifies.
  kOwner,
  // No owner: the walk ends with none.
  kNoOwner,
};
AgentOwnerStep AgentOwnerStepOf(std::string_view path,
                                bool above_speaker,
                                base::FunctionRef<std::optional<std::vector<std::string>>()> env);
// The process that owns an agent connection: from `pid` up through `parent` (0 or less when there is none) to the
// first process `has_app` takes. Null at launchd (1), at Rio itself (`self`: an agent never wears Rio's icon), after
// kMaxAgentProcessDepth steps or on a loop.
inline constexpr int kMaxAgentProcessDepth = 32;
std::optional<int> AgentAppProcess(int pid,
                                   int self,
                                   base::FunctionRef<int(int)> parent,
                                   base::FunctionRef<bool(int)> has_app);

// A ref from a snapshot: "e" and 1 to 6 digits.
bool IsAgentRef(std::string_view ref);
// "f1e2" is element e2 of the page's frame 1, "e2" one of the page itself (frame 0).
struct AgentRefPlace {
  int frame = 0;
  std::string ref;
};
AgentRefPlace AgentRefPlaceOf(std::string_view ref);
std::string AgentRefIn(int frame, std::string_view ref);
inline constexpr int kAgentMaxFrameNumber = 999;
// Keys rio press accepts: one printable character or a named key, with shift, control, alt or meta held before it
// ("Shift+Enter").
bool IsAgentKey(std::string_view key);
// A CSS selector wait may use. Tags, ids, classes, the combinators and attributes that say what an element is ([role],
// [type], [name], [data-testid], [data-test], [aria-label], [aria-busy], [aria-expanded], [disabled]): never one that
// could ask what a field holds ([value^=...], :checked, :valid), nor an escape that hides one.
bool IsAgentSelector(std::string_view selector);

// JSON-RPC answers.
std::string AgentResultLine(const base::Value& id, base::Value result);
std::string AgentErrorLine(const base::Value& id, int code, std::string_view message);

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_RULES_H_
