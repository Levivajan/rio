// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_rules.h"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace clu {
namespace {

TEST(CluAgentRulesTest, SensitivePagesPause) {
  EXPECT_EQ(ClassifyAgentPage(GURL("https://shop.example.com/checkout/step1"), {}), AgentPause::kPurchase);
  EXPECT_EQ(ClassifyAgentPage(GURL("https://example.com/login"), {}), AgentPause::kSignIn);
  EXPECT_EQ(ClassifyAgentPage(GURL("https://accounts.example.com/"), {}), AgentPause::kSignIn);
  EXPECT_EQ(ClassifyAgentPage(GURL("https://www.chase.com/"), {}), AgentPause::kBank);
  EXPECT_EQ(ClassifyAgentPage(GURL("https://mybank.example/"), {}), AgentPause::kBank);
  AgentPageFacts password;
  password.password_field = true;
  EXPECT_EQ(ClassifyAgentPage(GURL("https://example.com/a"), password), AgentPause::kSignIn);
  AgentPageFacts card;
  card.payment_field = true;
  EXPECT_EQ(ClassifyAgentPage(GURL("https://example.com/a"), card), AgentPause::kPurchase);
  EXPECT_EQ(ClassifyAgentPage(GURL("https://linear.app/acme/roadmap"), {}), AgentPause::kNone);
  EXPECT_EQ(ClassifyAgentPage(GURL("not a url"), {}), AgentPause::kNone);
}

// A sign-in form, a card field or a payment provider inside one of the page's frames pauses what is done on the page.
TEST(CluAgentRulesTest, WhatAFrameShowsCountsAsThePages) {
  const GURL url("https://example.com/a");
  AgentPageFacts page;
  AddAgentFrameFacts(page, {});
  EXPECT_EQ(ClassifyAgentPage(url, page), AgentPause::kNone);
  AgentPageFacts frame;
  frame.password_field = true;
  AddAgentFrameFacts(page, frame);
  EXPECT_EQ(ClassifyAgentPage(url, page), AgentPause::kSignIn);
  // A frame that shows nothing takes nothing away.
  AddAgentFrameFacts(page, {});
  EXPECT_EQ(ClassifyAgentPage(url, page), AgentPause::kSignIn);
  AgentPageFacts pays;
  pays.frame_hosts = {"js.stripe.com"};
  AddAgentFrameFacts(page, pays);
  AddAgentFrameFacts(page, pays);
  EXPECT_EQ(page.frame_hosts.size(), 1u);
  EXPECT_EQ(ClassifyAgentPage(url, page), AgentPause::kPurchase);
}

TEST(CluAgentRulesTest, BuyButtonsOnNeutralPagesPause) {
  const GURL product("https://www.amazon.com/dp/B000000000");
  AgentTargetFacts buy;
  buy.label = "Buy Now";
  EXPECT_EQ(ClassifyAgentAction(product, {}, &buy), AgentPause::kPurchase);
  AgentTargetFacts pay;
  pay.label = "Pay $49";
  EXPECT_EQ(ClassifyAgentAction(GURL("https://example.org/donate"), {}, &pay), AgentPause::kPurchase);
  for (const char* label : {"Place order", "Subscribe", "Checkout", "Check out", "Confirm purchase"}) {
    AgentTargetFacts target;
    target.label = label;
    EXPECT_EQ(ClassifyAgentAction(product, {}, &target), AgentPause::kPurchase) << label;
  }
  // Whole words only: PayPal's name or "Repayment terms" alone do not buy.
  EXPECT_FALSE(IsPurchaseLabel("Repayment terms"));
  EXPECT_FALSE(IsPurchaseLabel("Read more"));
  AgentTargetFacts read_more;
  read_more.label = "Read more";
  EXPECT_EQ(ClassifyAgentAction(product, {}, &read_more), AgentPause::kNone);
  EXPECT_EQ(ClassifyAgentAction(product, {}, nullptr), AgentPause::kNone);

  AgentTargetFacts card_form;
  card_form.label = "Continue";
  card_form.form_payment = true;
  EXPECT_EQ(ClassifyAgentAction(product, {}, &card_form), AgentPause::kPurchase);
  AgentTargetFacts password_form;
  password_form.label = "Continue";
  password_form.form_password = true;
  EXPECT_EQ(ClassifyAgentAction(product, {}, &password_form), AgentPause::kSignIn);
  AgentTargetFacts posts_to_order;
  posts_to_order.label = "Continue";
  posts_to_order.submit = true;
  posts_to_order.form_action = "/order/confirm";
  EXPECT_EQ(ClassifyAgentAction(product, {}, &posts_to_order), AgentPause::kPurchase);
  posts_to_order.form_action = "https://example.com/session/signin";
  EXPECT_EQ(ClassifyAgentAction(product, {}, &posts_to_order), AgentPause::kSignIn);
}

// Enter in a field submits its form: it pauses wherever clicking the form's submit button would, and no other key does.
TEST(CluAgentRulesTest, EnterInAFieldChecksItsFormLikeItsSubmitButton) {
  const GURL product("https://shop.example/dp/B0");
  AgentTargetFacts field;
  field.label = "Coupon";
  field.implicit_submit = true;
  field.submit_label = "Place order";
  // Clicking the field or typing in it submits nothing.
  EXPECT_EQ(ClassifyAgentAction(product, {}, &field), AgentPause::kNone);
  for (const char* key : {"Tab", "a", "Space"}) {
    const AgentTargetFacts typed = AgentEffectiveTarget(field, "press", key);
    EXPECT_EQ(ClassifyAgentAction(product, {}, &typed), AgentPause::kNone) << key;
  }
  const AgentTargetFacts filled = AgentEffectiveTarget(field, "fill", "Enter");
  EXPECT_EQ(ClassifyAgentAction(product, {}, &filled), AgentPause::kNone);
  // Enter is the Place order button.
  const AgentTargetFacts entered = AgentEffectiveTarget(field, "press", "Enter");
  EXPECT_TRUE(entered.submit);
  EXPECT_EQ(ClassifyAgentAction(product, {}, &entered), AgentPause::kPurchase);
  // A neutral button, but the form posts to checkout or sign-in.
  field.submit_label = "Apply";
  field.form_action = "/checkout/apply";
  const AgentTargetFacts to_checkout = AgentEffectiveTarget(field, "press", "Enter");
  EXPECT_EQ(ClassifyAgentAction(product, {}, &to_checkout), AgentPause::kPurchase);
  field.form_action = "https://accounts.example/oauth/token";
  const AgentTargetFacts to_sign_in = AgentEffectiveTarget(field, "press", "Enter");
  EXPECT_EQ(ClassifyAgentAction(product, {}, &to_sign_in), AgentPause::kSignIn);
  // A search box's Enter stays free.
  field.form_action = "/search";
  const AgentTargetFacts search = AgentEffectiveTarget(field, "press", "Enter");
  EXPECT_EQ(ClassifyAgentAction(product, {}, &search), AgentPause::kNone);
  // A textarea's Enter adds a line: the snapshot never marks it implicit, so nothing changes.
  AgentTargetFacts textarea;
  textarea.submit_label = "Place order";
  const AgentTargetFacts line = AgentEffectiveTarget(textarea, "press", "Enter");
  EXPECT_FALSE(line.submit);
  EXPECT_EQ(ClassifyAgentAction(product, {}, &line), AgentPause::kNone);
}

TEST(CluAgentRulesTest, PauseCardNamesTheActionAndItsTarget) {
  const GURL url("https://shop.example/cart");
  AgentTargetFacts buy;
  buy.label = "Place order";
  EXPECT_EQ(AgentActionText("click", "e4", "", &buy, url), "click \"Place order\" (e4) on shop.example");
  AgentTargetFacts email;
  email.label = "Email";
  EXPECT_EQ(AgentActionText("press", "e2", "Enter", &email, url), "press Enter in \"Email\" (e2) on shop.example");
  // fill never shows what it would type; an unknown ref shows the ref.
  EXPECT_EQ(AgentActionText("fill", "e7", "hunter2", nullptr, url), "fill e7 on shop.example");
  AgentTargetFacts long_label;
  long_label.label = std::string(500, 'x');
  EXPECT_LE(AgentActionText("click", "e1", "", &long_label, GURL()).size(), 100u);
}

// Enter in a field names what it submits, so the card never reads as harmless typing.
TEST(CluAgentRulesTest, PauseCardNamesWhatEnterSubmits) {
  const GURL url("https://shop.example/p/widget");
  AgentTargetFacts coupon;
  coupon.label = "Coupon";
  coupon.implicit_submit = true;
  coupon.submit_label = "Place order";
  coupon.form_action = "/checkout/place";
  EXPECT_EQ(AgentActionText("press", "e2", "Enter", &coupon, url),
            "press Enter in \"Coupon\" (e2), which submits \"Place order\" on shop.example");
  // A form that posts to another host says where.
  coupon.form_action = "https://pay.other.example/charge";
  EXPECT_EQ(AgentActionText("press", "e2", "Enter", &coupon, url),
            "press Enter in \"Coupon\" (e2), which submits \"Place order\" to pay.other.example, on shop.example");
  // A form with no button submits itself.
  coupon.submit_label.clear();
  coupon.form_action = "/checkout";
  EXPECT_EQ(AgentActionText("press", "e2", "Enter", &coupon, url),
            "press Enter in \"Coupon\" (e2), which submits its form on shop.example");
  // Other keys, and fill, are what they say.
  EXPECT_EQ(AgentActionText("press", "e2", "x", &coupon, url), "press x in \"Coupon\" (e2) on shop.example");
  EXPECT_EQ(AgentActionText("fill", "e2", "Enter", &coupon, url), "fill \"Coupon\" (e2) on shop.example");
}

// A program's code identity: its team and identifier when Apple's certificate for that team signs it, else its cdhash.
// The facts the pin and act scripts report for one element, read strictly: anything not in their shape is no facts.
TEST(CluAgentRulesTest, TargetFactsComeOnlyInTheirShape) {
  const base::ListValue coupon = base::ListValue()
                                     .Append("Coupon")
                                     .Append(false)
                                     .Append(false)
                                     .Append(true)
                                     .Append("/coupon/apply")
                                     .Append(true)
                                     .Append("Apply coupon");
  const std::optional<AgentTargetFacts> facts = AgentTargetFactsFrom(coupon);
  ASSERT_TRUE(facts);
  EXPECT_EQ(facts->label, "Coupon");
  EXPECT_FALSE(facts->submit);
  EXPECT_FALSE(facts->form_password);
  EXPECT_TRUE(facts->form_payment);
  EXPECT_EQ(facts->form_action, "/coupon/apply");
  EXPECT_TRUE(facts->implicit_submit);
  EXPECT_EQ(facts->submit_label, "Apply coupon");
  EXPECT_FALSE(AgentTargetFactsFrom(base::ListValue()));
  base::ListValue longer = coupon.Clone();
  longer.Append(1);
  EXPECT_FALSE(AgentTargetFactsFrom(longer));
  base::ListValue wrong = coupon.Clone();
  wrong[1] = base::Value("true");
  EXPECT_FALSE(AgentTargetFactsFrom(wrong));
  // Long strings are capped.
  base::ListValue huge = coupon.Clone();
  huge[0] = base::Value(std::string(5000, 'x'));
  huge[4] = base::Value(std::string(5000, 'y'));
  ASSERT_TRUE(AgentTargetFactsFrom(huge));
  EXPECT_LE(AgentTargetFactsFrom(huge)->label.size(), 200u);
  EXPECT_LE(AgentTargetFactsFrom(huge)->form_action.size(), 500u);
}

// After the snapshot the page puts Place order ahead of Apply coupon: on the snapshot's facts Enter in the coupon
// field is free, on the element's facts as they are now it is a purchase, and the card names Place order.
TEST(CluAgentRulesTest, TheElementAsItIsNowDecidesThePauseAndTheCard) {
  const GURL url("https://shop.example/coupon");
  const AgentPageFacts page;
  auto coupon = [](std::string_view default_button) {
    return AgentTargetFactsFrom(base::ListValue()
                                    .Append("Coupon")
                                    .Append(false)
                                    .Append(false)
                                    .Append(false)
                                    .Append("/coupon/apply")
                                    .Append(true)
                                    .Append(default_button));
  };
  const std::optional<AgentTargetFacts> snapshot = coupon("Apply coupon");
  const std::optional<AgentTargetFacts> now = coupon("Place order");
  ASSERT_TRUE(snapshot && now);
  const AgentTargetFacts then_enter = AgentEffectiveTarget(*snapshot, "press", "Enter");
  const AgentTargetFacts now_enter = AgentEffectiveTarget(*now, "press", "Enter");
  EXPECT_EQ(ClassifyAgentAction(url, page, &then_enter), AgentPause::kNone);
  EXPECT_EQ(ClassifyAgentAction(url, page, &now_enter), AgentPause::kPurchase);
  EXPECT_EQ(AgentActionText("press", "e1", "Enter", &*now, url),
            "press Enter in \"Coupon\" (e1), which submits \"Place order\" on shop.example");
}

TEST(CluAgentRulesTest, CodeIdentityIsTheTeamOrTheCdhash) {
  EXPECT_EQ(AgentCodeIdentity("Q6L2SF6YDW", "com.anthropic.claude-code", "AB12", false),
            "team:Q6L2SF6YDW/com.anthropic.claude-code");
  EXPECT_EQ(AgentCodeIdentity("", "a.out", "AB12CD", false), "cdhash:ab12cd");
  EXPECT_EQ(AgentCodeIdentity("Q6L2SF6YDW", "", "AB12", false), "cdhash:ab12");
  EXPECT_EQ(AgentCodeIdentity("", "", "", false), "");
  // Apple's own code (Terminal, /bin/zsh) by its signing identifier, which an OS update keeps.
  EXPECT_EQ(AgentCodeIdentity("", "com.apple.Terminal", "AB12", true), "apple:com.apple.Terminal");
  EXPECT_EQ(AgentCodeIdentity("", "", "AB12", true), "cdhash:ab12");
}

// Who calls is the program the kernel and its signature report, with the app it runs in, never the name it sends.
TEST(CluAgentRulesTest, CallerIdentityIsTheProgramAndItsApp) {
  constexpr char kTerminal[] = "/System/Applications/Utilities/Terminal.app";
  // Two programs run from the same Terminal are two identities; the same program reconnecting is one.
  EXPECT_NE(AgentCallerIdentity(kTerminal, "team:Q6L2SF6YDW/claude", "", 3), AgentCallerIdentity(kTerminal, "cdhash:ab12", "", 3));
  EXPECT_EQ(AgentCallerIdentity(kTerminal, "cdhash:ab12", "", 3), AgentCallerIdentity(kTerminal, "cdhash:ab12", "", 9));
  // The same program in another app is another identity.
  EXPECT_NE(AgentCallerIdentity(kTerminal, "cdhash:ab12", "", 3), AgentCallerIdentity("/Applications/iTerm.app", "cdhash:ab12", "", 3));
  EXPECT_NE(AgentCallerIdentity("", "cdhash:ab12", "", 3), AgentCallerIdentity(kTerminal, "cdhash:ab12", "", 3));
  // No code identity: the connection alone, shared with no other.
  EXPECT_EQ(AgentCallerIdentity(kTerminal, "", "", 3), "connection:3");
  EXPECT_NE(AgentCallerIdentity(kTerminal, "", "", 3), AgentCallerIdentity(kTerminal, "", "", 4));
  // A path can't pass for a code identity.
  EXPECT_NE(AgentCallerIdentity("", "cdhash:ab12", "", 3), AgentCallerIdentity("cdhash:ab12", "", "", 3));
}

// A connection the rio tool relays is bound to the exact process that ran rio, so a process that starts rio and then
// execs into the user's agent shares nothing with that agent's session.
TEST(CluAgentRulesTest, RioRelayIsBoundToTheProcessThatRanIt) {
  constexpr char kTerminal[] = "/System/Applications/Utilities/Terminal.app";
  constexpr char kClaude[] = "team:Q6L2SF6YDW/claude";
  // The same process relaying twice (rio mcp reconnecting, two rio commands from one shell) is one identity.
  EXPECT_EQ(AgentCallerIdentity(kTerminal, kClaude, "4100.7", 3), AgentCallerIdentity(kTerminal, kClaude, "4100.7", 9));
  // The same program in another process, or the same pid after an exec (a new pidversion), is another.
  EXPECT_NE(AgentCallerIdentity(kTerminal, kClaude, "4100.7", 3), AgentCallerIdentity(kTerminal, kClaude, "5200.3", 3));
  EXPECT_NE(AgentCallerIdentity(kTerminal, kClaude, "4100.7", 3), AgentCallerIdentity(kTerminal, kClaude, "4100.8", 3));
  // A relay never shares the program's direct connections' grant.
  EXPECT_NE(AgentCallerIdentity(kTerminal, kClaude, "4100.7", 3), AgentCallerIdentity(kTerminal, kClaude, "", 3));
  // A parent whose code couldn't be read through its audit token is unknown: the connection alone.
  EXPECT_EQ(AgentCallerIdentity(kTerminal, "", "4100.7", 3), "connection:3");
  // The bound process reads back out of the identity, so a session can end once that process exits.
  EXPECT_EQ(AgentIdentityProcess(AgentCallerIdentity(kTerminal, kClaude, "4100.7", 3)), "4100.7");
  EXPECT_EQ(AgentIdentityProcess(AgentCallerIdentity(kTerminal, kClaude, "", 3)), "");
  EXPECT_EQ(AgentIdentityProcess("connection:3"), "");
}

// An approval is remembered for the program, never the process: every run of one script in Claude is one program, and
// another executable, another signature or another app is another.
TEST(CluAgentRulesTest, ProgramIsTheExecutableItsCodeAndItsApp) {
  constexpr char kClaudeApp[] = "/Applications/Claude.app";
  constexpr char kPython[] = "/Users/me/.pyenv/versions/3.12.12/bin/python3.12";
  const std::string python = AgentCallerProgram(kClaudeApp, kPython, "cdhash:f06b", "4100.7", false);
  EXPECT_EQ(python, AgentCallerProgram(kClaudeApp, kPython, "cdhash:f06b", "5200.1", false));
  EXPECT_EQ(python, AgentCallerProgram(kClaudeApp, kPython, "cdhash:f06b", "", false));
  EXPECT_NE(python, AgentCallerProgram(kClaudeApp, "/usr/bin/python3", "cdhash:f06b", "4100.7", false));
  EXPECT_NE(python, AgentCallerProgram(kClaudeApp, kPython, "cdhash:9a10", "4100.7", false));
  EXPECT_NE(python,
            AgentCallerProgram("/System/Applications/Utilities/Terminal.app", kPython, "cdhash:f06b", "4100.7", false));
  // A caller whose code or executable couldn't be read is no program: it is remembered for nothing.
  EXPECT_EQ(AgentCallerProgram(kClaudeApp, kPython, "", "4100.7", false), "");
  EXPECT_EQ(AgentCallerProgram(kClaudeApp, "", "cdhash:f06b", "4100.7", false), "");
  // Apple's own apps, and a team's agent binary, are remembered across runs.
  const std::string terminal = AgentCallerProgram("/System/Applications/Utilities/Terminal.app",
                                                  "/System/Applications/Utilities/Terminal.app",
                                                  "apple:com.apple.Terminal", "300.1", false);
  EXPECT_EQ(terminal, AgentCallerProgram("/System/Applications/Utilities/Terminal.app",
                                         "/System/Applications/Utilities/Terminal.app", "apple:com.apple.Terminal",
                                         "301.4", false));
  constexpr char kXcode[] = "/Applications/Xcode.app";
  EXPECT_EQ(AgentCallerProgram(kXcode, "/Applications/Xcode.app/Contents/MacOS/Xcode", "apple:com.apple.dt.Xcode",
                               "", false),
            AgentCallerProgram(kXcode, "/Applications/Xcode.app/Contents/MacOS/Xcode", "apple:com.apple.dt.Xcode",
                               "88.2", false));
  EXPECT_EQ(AgentCallerProgram(kClaudeApp, "/Users/me/.local/bin/claude", "team:Q6L2SF6YDW/com.anthropic.claude",
                               "4100.7", false),
            AgentCallerProgram(kClaudeApp, "/Users/me/.local/bin/claude", "team:Q6L2SF6YDW/com.anthropic.claude",
                               "5200.1", false));
}

// A shell, or Apple's code outside its own app, runs whatever it is given, so its Allow is remembered
// for that process only. An Allow given to an interactive zsh in Terminal never lets in a later ./install.sh that
// zsh runs, nor a python3 script after another one was allowed.
TEST(CluAgentRulesTest, AShellOrApplesCommandLineCodeIsRememberedForItsProcess) {
  constexpr char kTerminal[] = "/System/Applications/Utilities/Terminal.app";
  const std::string zsh = AgentCallerProgram(kTerminal, "/bin/zsh", "apple:com.apple.zsh", "4100.7", true);
  EXPECT_FALSE(zsh.empty());
  EXPECT_EQ(zsh, AgentCallerProgram(kTerminal, "/bin/zsh", "apple:com.apple.zsh", "4100.7", true));
  EXPECT_NE(zsh, AgentCallerProgram(kTerminal, "/bin/zsh", "apple:com.apple.zsh", "4377.1", true));
  // The same pid after an exec is another process.
  EXPECT_NE(zsh, AgentCallerProgram(kTerminal, "/bin/zsh", "apple:com.apple.zsh", "4100.8", true));
  // A Homebrew shell is a shell by IsKnownShell, not by its signature.
  constexpr char kBrewBash[] = "/opt/homebrew/Cellar/bash/5.2.37/bin/bash";
  EXPECT_NE(AgentCallerProgram(kTerminal, kBrewBash, "cdhash:ab12", "500.1", true),
            AgentCallerProgram(kTerminal, kBrewBash, "cdhash:ab12", "501.1", true));
  // Apple's interpreters and tools in Terminal: python3 from the Command Line Tools sits in its own Python.app, which
  // isn't the app that owns the process.
  for (const char* exe : {"/usr/bin/python3", "/usr/bin/osascript", "/usr/bin/time",
                          "/Library/Developer/CommandLineTools/Library/Frameworks/Python3.framework/Versions/3.9/"
                          "Resources/Python.app/Contents/MacOS/Python"}) {
    EXPECT_NE(AgentCallerProgram(kTerminal, exe, "apple:com.apple.python3", "600.1", false),
              AgentCallerProgram(kTerminal, exe, "apple:com.apple.python3", "601.1", false))
        << exe;
    EXPECT_NE(AgentCallerProgram("", exe, "apple:com.apple.python3", "600.1", false),
              AgentCallerProgram("", exe, "apple:com.apple.python3", "601.1", false))
        << exe;
  }
  // With no process to bind to, such a program is remembered for nothing.
  EXPECT_EQ(AgentCallerProgram(kTerminal, "/bin/zsh", "apple:com.apple.zsh", "", true), "");
  EXPECT_EQ(AgentCallerProgram("", "/bin/sleep", "apple:com.apple.sleep", "", false), "");
  EXPECT_EQ(AgentCallerProgram(kTerminal, kBrewBash, "cdhash:ab12", "", true), "");
  // An app's name prefix isn't its bundle.
  EXPECT_EQ(AgentCallerProgram(kTerminal, "/System/Applications/Utilities/Terminal.app.d/zsh", "apple:com.apple.zsh",
                               "", false),
            "");
}

// Only a shell started for one command passes rio through to the program
// that ran it; a script file or an interactive shell is the program, so a cloned repo's ./build.sh asks for itself.
TEST(CluAgentRulesTest, OnlyAShellRunningOneCommandIsWalkedPast) {
  using Args = std::vector<std::string>;
  EXPECT_TRUE(ShellRunsOneCommand(Args{"/bin/zsh", "-c", "rio click e2"}));
  EXPECT_TRUE(ShellRunsOneCommand(Args{"/bin/zsh", "-c", "-l", "source x && eval 'rio snapshot'"}));
  EXPECT_TRUE(ShellRunsOneCommand(Args{"bash", "-lc", "rio tabs"}));
  EXPECT_TRUE(ShellRunsOneCommand(Args{"sh", "-e", "-c", "rio tabs"}));
  EXPECT_FALSE(ShellRunsOneCommand(Args{"/bin/bash", "./build.sh"}));
  EXPECT_FALSE(ShellRunsOneCommand(Args{"/bin/bash", "-e", "./build.sh", "-c"}));
  EXPECT_FALSE(ShellRunsOneCommand(Args{"-zsh"}));
  EXPECT_FALSE(ShellRunsOneCommand(Args{"/bin/zsh", "-l"}));
  EXPECT_FALSE(ShellRunsOneCommand(Args{"/bin/zsh", "--", "-c"}));
  EXPECT_FALSE(ShellRunsOneCommand(Args{"/bin/bash", "--rcfile", "x"}));
  EXPECT_FALSE(ShellRunsOneCommand(Args{}));
}

// An agent whose Bash tool runs a Homebrew zsh, bash or fish from $SHELL keeps one caller across its
// commands, since that shell is walked past by its code identity; a program that only bears a shell's name, or any
// other program, still stops the walk and is the caller.
TEST(CluAgentRulesTest, KnownShellsByTheirCodeIdentityAreWalkedPast) {
  const std::vector<std::string> listed = {"/bin/zsh", "/bin/bash", "/opt/homebrew/Cellar/zsh/5.9/bin/zsh",
                                           "/opt/local/bin/bash"};
  // Apple's own shells, as before.
  EXPECT_TRUE(IsKnownShell("/bin/zsh", "apple:com.apple.zsh", true, {}));
  EXPECT_TRUE(IsKnownShell("/bin/tcsh", "apple:com.apple.tcsh", true, {}));
  EXPECT_FALSE(IsKnownShell("/bin/zsh", "", false, {}));
  // Homebrew's shells, ad hoc signed, from their kegs whether or not /etc/shells lists them.
  EXPECT_TRUE(IsKnownShell("/opt/homebrew/Cellar/zsh/5.9/bin/zsh", "cdhash:ab12", false, {}));
  EXPECT_TRUE(IsKnownShell("/opt/homebrew/Cellar/bash/5.2.37/bin/bash", "cdhash:ab12", false, {}));
  EXPECT_TRUE(IsKnownShell("/opt/homebrew/Cellar/fish/4.0.2/bin/fish", "cdhash:ab12", false, {}));
  EXPECT_TRUE(IsKnownShell("/usr/local/Cellar/bash/5.2.37/bin/bash", "cdhash:ab12", false, {}));
  EXPECT_TRUE(IsKnownShell("/opt/homebrew/Cellar/ksh93/1.0.10/bin/ksh", "cdhash:ab12", false, {}));
  // Another build /etc/shells lists (MacPorts).
  EXPECT_TRUE(IsKnownShell("/opt/local/bin/bash", "cdhash:ab12", false, listed));
  // Never by name alone: no valid signature, a place neither /etc/shells nor Homebrew names, another keg's file.
  EXPECT_FALSE(IsKnownShell("/opt/homebrew/Cellar/zsh/5.9/bin/zsh", "", false, listed));
  EXPECT_FALSE(IsKnownShell("/tmp/zsh", "cdhash:ab12", false, listed));
  EXPECT_FALSE(IsKnownShell("/tmp/zsh", "apple:com.apple.zsh", true, listed));
  EXPECT_FALSE(IsKnownShell("/Users/me/Cellar/zsh/5.9/bin/zsh", "cdhash:ab12", false, listed));
  EXPECT_FALSE(IsKnownShell("/opt/homebrew/Cellar/node/22.1/bin/zsh", "cdhash:ab12", false, listed));
  EXPECT_FALSE(IsKnownShell("/opt/homebrew/Cellar/zsh/5.9/libexec/bin/zsh", "cdhash:ab12", false, listed));
  EXPECT_FALSE(IsKnownShell("/opt/homebrew/Cellar/zsh/../bin/zsh", "cdhash:ab12", false, listed));
  EXPECT_FALSE(IsKnownShell("zsh", "cdhash:ab12", false, std::vector<std::string>{"zsh"}));
  // Programs that aren't shells stop the walk however they're signed or wherever they live.
  EXPECT_FALSE(IsKnownShell("/opt/homebrew/Cellar/node/22.1/bin/node", "cdhash:ab12", false, listed));
  EXPECT_FALSE(IsKnownShell("/opt/homebrew/Cellar/python@3.13/3.13.1/bin/python3", "cdhash:ab12", false, listed));
  EXPECT_FALSE(IsKnownShell("/usr/bin/time", "apple:com.apple.time", true, listed));
  EXPECT_FALSE(IsKnownShell("/Applications/Claude.app", "team:Q6L2SF6YDW/com.anthropic.claudefordesktop", false,
                            std::vector<std::string>{"/Applications/Claude.app"}));
  // A Homebrew shell the way Claude Code runs it, `$SHELL -c -l "..."`, runs one command; its interactive self doesn't.
  EXPECT_TRUE(ShellRunsOneCommand({"/opt/homebrew/bin/zsh", "-c", "-l", "rio click e2"}));
  EXPECT_TRUE(ShellRunsOneCommand({"/opt/homebrew/bin/fish", "-c", "rio tabs"}));
  EXPECT_FALSE(ShellRunsOneCommand({"-fish"}));
}

// The sheet says who is really asking.
TEST(CluAgentRulesTest, CallerFromNamesTheAppOrTheProgram) {
  constexpr char kTerminal[] = "/System/Applications/Utilities/Terminal.app";
  constexpr char kClaude[] = "team:Q6L2SF6YDW/com.anthropic.claudefordesktop";
  constexpr char kHome[] = "/Users/ada";
  EXPECT_EQ(AgentCallerFrom("/Applications/Claude.app", "/Applications/Claude.app", kClaude, kHome), "Claude");
  EXPECT_EQ(AgentCallerFrom("/Applications/Claude.app", "/Applications/Claude.app/Contents/MacOS/claude", kClaude,
                            kHome),
            "Claude");
  EXPECT_EQ(AgentCallerFrom("/Users/ada/Applications/Claude.app", "/Users/ada/Applications/Claude.app", kClaude,
                            "/Users/ada/"),
            "Claude");
  EXPECT_EQ(AgentCallerFrom(kTerminal, "/tmp/tool", "team:ABCDE12345/tool", kHome), "/tmp/tool in Terminal");
  EXPECT_EQ(AgentCallerFrom("", "/tmp/tool", "team:ABCDE12345/tool", kHome), "/tmp/tool");
  EXPECT_EQ(AgentCallerFrom(kTerminal, "", "apple:com.apple.Terminal", kHome), "Terminal");
  EXPECT_EQ(AgentCallerFrom("", "", "", kHome), "an unknown program");
  // A sibling folder named like the app is not inside it.
  EXPECT_EQ(AgentCallerFrom("/Applications/Claude.app", "/Applications/Claude.app2/tool", kClaude, kHome),
            "/Applications/Claude.app2/tool in Claude");
  // A bundle anyone could write names itself by its full path, and a program no team or
  // Apple signs says it is not verified.
  EXPECT_EQ(AgentCallerFrom("/tmp/x/Claude.app", "/tmp/x/Claude.app", "team:ABCDE12345/x", kHome), "/tmp/x/Claude.app");
  EXPECT_EQ(AgentCallerFrom("/Applications/Claude.app", "/Applications/Claude.app", "cdhash:ab12", kHome),
            "/Applications/Claude.app, not verified");
  EXPECT_EQ(AgentCallerFrom(kTerminal, "/opt/homebrew/bin/node", "cdhash:ab12", kHome),
            "/opt/homebrew/bin/node in Terminal, not verified");
  EXPECT_EQ(AgentCallerFrom("", "/tmp/tool", "", kHome), "/tmp/tool, not verified");
  // Apple's code copied off the system volume is named by its path.
  EXPECT_EQ(AgentCallerFrom("/tmp/x/Claude.app", "/tmp/x/Claude.app", "apple:com.apple.finder", kHome),
            "/tmp/x/Claude.app");
  EXPECT_EQ(AgentCallerFrom("/System/Library/CoreServices/Finder.app", "", "apple:com.apple.finder", kHome), "Finder");
  EXPECT_LE(AgentCallerFrom("", std::string(2000, 'x'), "", kHome).size(), 300u);
}

// A name's icon stands for the caller only when the caller's app is that agent's app.
TEST(CluAgentRulesTest, NameIconOnlyFromTheAgentsOwnApp) {
  constexpr char kAnthropic[] = "team:Q6L2SF6YDW/com.anthropic.claudefordesktop";
  EXPECT_TRUE(IsAgentAppFor("Claude Code", "com.anthropic.claudefordesktop", kAnthropic));
  EXPECT_FALSE(IsAgentAppFor("Claude Code", "com.apple.Terminal", "apple:com.apple.Terminal"));
  EXPECT_FALSE(IsAgentAppFor("Claude Code", "", kAnthropic));
  EXPECT_FALSE(IsAgentAppFor("Some Agent", "com.anthropic.claudefordesktop", kAnthropic));
  EXPECT_TRUE(IsAgentAppFor("codex", "com.openai.chat", "team:2DC432GLL2/com.openai.chat"));
  // Claude's bundle id on code another team or nobody signed is not Claude.
  EXPECT_FALSE(IsAgentAppFor("Claude Code", "com.anthropic.claudefordesktop", "team:ABCDE12345/com.anthropic.claudefordesktop"));
  EXPECT_FALSE(IsAgentAppFor("Claude Code", "com.anthropic.claudefordesktop", "cdhash:ab12"));
  EXPECT_FALSE(IsAgentAppFor("Claude Code", "com.anthropic.claudefordesktop", ""));
}

TEST(CluAgentRulesTest, PaymentFramesMakeAPurchasePage) {
  EXPECT_TRUE(IsPaymentFrameHost("js.stripe.com"));
  EXPECT_TRUE(IsPaymentFrameHost("checkoutshopper-live.adyen.com"));
  EXPECT_TRUE(IsPaymentFrameHost("www.paypal.com"));
  EXPECT_TRUE(IsPaymentFrameHost("pay.google.com"));
  EXPECT_FALSE(IsPaymentFrameHost("www.youtube.com"));
  EXPECT_FALSE(IsPaymentFrameHost(""));
  EXPECT_FALSE(IsPaymentFrameHost("not a host"));
  AgentPageFacts page;
  page.frame_hosts = {"www.youtube.com", "js.stripe.com"};
  EXPECT_EQ(ClassifyAgentPage(GURL("https://example.org/donate"), page), AgentPause::kPurchase);
}

TEST(CluAgentRulesTest, KeyStrokesForTrustedInput) {
  std::optional<AgentKeyStroke> tab = AgentKeyStrokeFor("Tab");
  ASSERT_TRUE(tab);
  EXPECT_EQ(tab->code, "Tab");
  EXPECT_EQ(tab->windows_key_code, 0x09);
  EXPECT_EQ(tab->text, 0);
  std::optional<AgentKeyStroke> a = AgentKeyStrokeFor("a");
  ASSERT_TRUE(a);
  EXPECT_EQ(a->key, "a");
  EXPECT_EQ(a->code, "KeyA");
  EXPECT_EQ(a->windows_key_code, 'A');
  EXPECT_EQ(a->text, u'a');
  EXPECT_EQ(AgentKeyStrokeFor("Enter")->text, u'\r');
  EXPECT_EQ(AgentKeyStrokeFor("ArrowDown")->windows_key_code, 0x28);
  EXPECT_EQ(AgentKeyStrokeFor("7")->code, "Digit7");
  EXPECT_EQ(AgentKeyStrokeFor("Space")->key, " ");
  EXPECT_FALSE(AgentKeyStrokeFor("Hyper+Q"));
}

TEST(CluAgentRulesTest, TruncatesOnCharacterBoundaries) {
  // 39 three-byte characters are 117 bytes; the 40th would end at byte 120 only whole.
  std::string title;
  for (int i = 0; i < 41; ++i) {
    title += "\xE6\x97\xA5";  // 日
  }
  const std::string cut = TruncateAgentText(title, 119);
  EXPECT_EQ(cut.size(), 117u);
  EXPECT_TRUE(base::IsStringUTF8(cut));
  EXPECT_EQ(TruncateAgentText("short", 120), "short");
}

TEST(CluAgentRulesTest, ParsesCallsAndRefusesJunk) {
  std::optional<AgentCall> call =
      ParseAgentCall(R"({"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"click","arguments":{"ref":"e2"}}})");
  ASSERT_TRUE(call);
  EXPECT_EQ(call->method, "click");
  EXPECT_EQ(call->id.GetInt(), 3);
  EXPECT_EQ(*call->args.FindString("ref"), "e2");
  std::optional<AgentCall> direct = ParseAgentCall(R"({"id":"a","method":"spaces"})");
  ASSERT_TRUE(direct);
  EXPECT_EQ(direct->method, "spaces");
  EXPECT_FALSE(ParseAgentCall(""));
  EXPECT_FALSE(ParseAgentCall("not json"));
  EXPECT_FALSE(ParseAgentCall("[1,2]"));
  EXPECT_FALSE(ParseAgentCall(R"({"id":1})"));
  EXPECT_FALSE(ParseAgentCall(R"({"id":1,"method":"tools/call","params":{}})"));
  EXPECT_FALSE(ParseAgentCall(std::string(kAgentMaxLineBytes + 1, ' ')));
}

TEST(CluAgentRulesTest, ReadArgumentsAreCheckedAndCapped) {
  auto parse = [](std::string_view json) {
    return ParseAgentReadArgs(base::JSONReader::Read(json, base::JSON_PARSE_RFC)->GetDict());
  };
  const auto plain = parse("{}");
  ASSERT_TRUE(plain.has_value());
  EXPECT_EQ(plain->offset, 0u);
  EXPECT_EQ(plain->limit, kAgentReadDefaultLimit);
  EXPECT_TRUE(plain->find.empty());

  const auto paged = parse(R"({"offset":40,"limit":10.0,"find":"Total"})");
  ASSERT_TRUE(paged.has_value());
  EXPECT_EQ(paged->offset, 40u);
  EXPECT_EQ(paged->limit, 10u);
  EXPECT_EQ(paged->find, "Total");

  // A limit above the maximum is lowered to it.
  EXPECT_EQ(parse(R"({"limit":99999999})")->limit, kAgentReadMaxLimit);
  EXPECT_FALSE(parse(R"({"offset":-1})").has_value());
  EXPECT_FALSE(parse(R"({"offset":1.5})").has_value());
  EXPECT_FALSE(parse(R"({"offset":"9"})").has_value());
  EXPECT_FALSE(parse(R"({"limit":0})").has_value());
  EXPECT_FALSE(parse(R"({"find":7})").has_value());
  EXPECT_FALSE(parse(base::StrCat({R"({"find":")", std::string(kAgentReadMaxFind + 1, 'x'), R"("})"})).has_value());
}

TEST(CluAgentRulesTest, ReadAnswersInPartsThatEndOnABlock) {
  const std::string text = "# Accounts\nChecking | $1,204.10 [e1 link]\nSavings | $88.00 [e2 link]";
  AgentReadArgs args;
  EXPECT_EQ(AgentReadAnswer("t1  Bank", text, false, args), "t1  Bank\n" + text);

  // The part stops after the last whole block that fits, and the note says where to go on.
  args.limit = 30;
  const std::string first = AgentReadAnswer("t1", text, false, args);
  EXPECT_EQ(first, "t1\n# Accounts\n[Characters 0 to 11 of 68. Read on with offset 11.]");

  args.offset = 11;
  args.limit = 40;
  const std::string second = AgentReadAnswer("t1", text, false, args);
  EXPECT_NE(second.find("Checking | $1,204.10 [e1 link]\n[Characters 11 to 42 of 68. Read on with offset 42.]"),
            std::string::npos);

  args.offset = 42;
  const std::string last = AgentReadAnswer("t1", text, false, args);
  EXPECT_NE(last.find("Savings | $88.00 [e2 link]\n[Characters 42 to 68 of 68. This is the end.]"), std::string::npos);

  args.offset = 68;
  EXPECT_NE(AgentReadAnswer("t1", text, false, args).find("[Nothing at offset 68. The text has 68 characters.]"),
            std::string::npos);
}

TEST(CluAgentRulesTest, ReadNeverSplitsACharacterAndAlwaysMovesOn) {
  // One long block of emoji, two UTF-16 units each: a limit landing inside one stops before it.
  std::string text;
  for (int i = 0; i < 4; ++i) {
    text += "\xF0\x9F\x98\x80";
  }
  AgentReadArgs args;
  args.limit = 3;
  EXPECT_EQ(AgentReadAnswer("t", text, false, args),
            "t\n\xF0\x9F\x98\x80\n[Characters 0 to 2 of 8. Read on with offset 2.]");
  // A limit smaller than the character still returns it, so paging can't stall.
  args.limit = 1;
  EXPECT_EQ(AgentReadAnswer("t", text, false, args),
            "t\n\xF0\x9F\x98\x80\n[Characters 0 to 2 of 8. Read on with offset 2.]");
  // An offset inside a character starts at the next one.
  args.offset = 1;
  args.limit = 2;
  EXPECT_EQ(AgentReadAnswer("t", text, false, args),
            "t\n\xF0\x9F\x98\x80\n[Characters 2 to 4 of 8. Read on with offset 4.]");
}

TEST(CluAgentRulesTest, ReadSaysWhenThePageWasCut) {
  AgentReadArgs args;
  EXPECT_NE(AgentReadAnswer("t", "Some text", true, args).find("[Rio stopped reading here"), std::string::npos);
  EXPECT_EQ(AgentReadAnswer("t", "Some text", false, args).find("[Rio stopped reading here"), std::string::npos);
  // Only the last part says so.
  args.limit = 5;
  EXPECT_EQ(AgentReadAnswer("t", "Some\ntext", true, args).find("[Rio stopped reading here"), std::string::npos);
  EXPECT_NE(AgentReadAnswer("t", "", false, AgentReadArgs()).find("[No text on this page.]"), std::string::npos);
}

TEST(CluAgentRulesTest, ReadFindReturnsOnlyMatchingBlocks) {
  const std::string text = "Checking | $10 [e1 link]\nSavings | $20\nÉTÉ BALANCE | $30";
  AgentReadArgs args;
  args.find = "SAVINGS";
  EXPECT_EQ(AgentReadAnswer("t", text, false, args), "t\nSavings | $20");
  // Case folds beyond ASCII, and a match keeps its refs.
  args.find = "été";
  EXPECT_EQ(AgentReadAnswer("t", text, false, args), "t\nÉTÉ BALANCE | $30");
  args.find = "checking";
  EXPECT_EQ(AgentReadAnswer("t", text, false, args), "t\nChecking | $10 [e1 link]");
  args.find = "mortgage";
  EXPECT_EQ(AgentReadAnswer("t", text, false, args), "t\n[None of the page's 3 blocks hold \"mortgage\".]");
}

TEST(CluAgentRulesTest, NamesRefsAndKeys) {
  EXPECT_EQ(CleanAgentClientName("  Claude Code \n"), "Claude Code");
  EXPECT_EQ(CleanAgentClientName(""), "An agent");
  EXPECT_EQ(CleanAgentClientName(std::string(200, 'x')).size(), kAgentMaxClientChars);
  EXPECT_TRUE(IsAgentRef("e2"));
  EXPECT_FALSE(IsAgentRef("e"));
  EXPECT_FALSE(IsAgentRef("x2"));
  EXPECT_FALSE(IsAgentRef("e12345678"));
  // One of a frame's.
  EXPECT_TRUE(IsAgentRef("f1e2"));
  EXPECT_TRUE(IsAgentRef("f999e2"));
  for (const char* ref : {"f1", "fe2", "f0e2", "f01e2", "f1234e2", "f1e", "f-1e2", "f1 e2", "ff1e2", "f1f2e3"}) {
    EXPECT_FALSE(IsAgentRef(ref)) << ref;
  }
  EXPECT_EQ(AgentRefPlaceOf("f12e3").frame, 12);
  EXPECT_EQ(AgentRefPlaceOf("f12e3").ref, "e3");
  EXPECT_EQ(AgentRefPlaceOf("e3").frame, 0);
  EXPECT_EQ(AgentRefPlaceOf("e3").ref, "e3");
  EXPECT_EQ(AgentRefPlaceOf("").ref, "");
  EXPECT_EQ(AgentRefIn(12, "e3"), "f12e3");
  EXPECT_EQ(AgentRefIn(0, "e3"), "e3");
  EXPECT_TRUE(IsAgentKey("Enter"));
  EXPECT_TRUE(IsAgentKey("a"));
  // Chords reach the page only: the controller's key events skip Rio's own shortcuts, so Meta+Q never quits Rio.
  EXPECT_TRUE(IsAgentKey("Meta+Q"));
  EXPECT_TRUE(IsAgentKey("Shift+Tab"));
  EXPECT_TRUE(IsAgentKey("+"));
  EXPECT_TRUE(IsAgentKey("Shift++"));
  EXPECT_FALSE(IsAgentKey("Meta+"));
  EXPECT_FALSE(IsAgentKey("Hyper+a"));
  EXPECT_FALSE(IsAgentKey("F5"));
}

TEST(CluAgentRulesTest, ChordsHoldTheirKeysAndTypeNothing) {
  std::optional<AgentKeyStroke> tab = AgentKeyStrokeFor("Shift+Tab");
  ASSERT_TRUE(tab);
  EXPECT_EQ(tab->key, "Tab");
  EXPECT_EQ(tab->modifiers, kAgentShift);
  std::optional<AgentKeyStroke> k = AgentKeyStrokeFor("cmd+shift+k");
  ASSERT_TRUE(k);
  EXPECT_EQ(k->key, "K");
  EXPECT_EQ(k->code, "KeyK");
  EXPECT_EQ(k->modifiers, kAgentShift | kAgentMeta);
  EXPECT_EQ(k->text, 0);
  EXPECT_EQ(AgentKeyStrokeFor("Shift+a")->text, u'A');
  EXPECT_EQ(AgentKeyStrokeFor("Control+Enter")->text, 0);
}

base::expected<AgentAction, std::string> Parse(std::string_view tool, std::string_view json) {
  return ParseAgentAction(tool, *base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC));
}

TEST(CluAgentRulesTest, ActionsParseTheirArguments) {
  const AgentAction click = *Parse("click", R"({"ref":"e2","button":"right","count":2,"modifiers":["shift","meta"]})");
  EXPECT_EQ(click.ref, "e2");
  EXPECT_EQ(click.button, "right");
  EXPECT_EQ(click.count, 2);
  EXPECT_EQ(click.modifiers, kAgentShift | kAgentMeta);
  EXPECT_FALSE(Parse("click", R"({"ref":"e2","count":4})").has_value());
  EXPECT_FALSE(Parse("click", R"({"ref":"e2","modifiers":["hyper"]})").has_value());
  EXPECT_FALSE(Parse("click", R"({"ref":"#buy"})").has_value());
  EXPECT_TRUE(Parse("scroll", R"({"direction":"down"})").has_value());
  EXPECT_FALSE(Parse("scroll", "{}").has_value());
  EXPECT_FALSE(Parse("hover", "{}").has_value());
  EXPECT_TRUE(Parse("type", R"({"ref":"e1","text":"a\nb"})").has_value());
  EXPECT_FALSE(Parse("type", R"({"ref":"e1","text":"a\tb"})").has_value());
  EXPECT_FALSE(Parse("type", R"({"ref":"e1","text":""})").has_value());
  EXPECT_TRUE(Parse("type", R"({"ref":"e1","text":"","clear":true})").has_value());
  EXPECT_FALSE(Parse("drag", R"({"ref":"e1"})").has_value());
  EXPECT_FALSE(Parse("drag", R"({"ref":"e1","to":"lane"})").has_value());
  EXPECT_EQ(Parse("drag", R"({"ref":"e1","dx":-40})")->dx, -40);
  // Within one frame only.
  EXPECT_TRUE(Parse("drag", R"({"ref":"f1e1","to":"f1e4"})").has_value());
  EXPECT_TRUE(Parse("drag", R"({"ref":"f1e1","dy":30})").has_value());
  EXPECT_FALSE(Parse("drag", R"({"ref":"f1e1","to":"e4"})").has_value());
  EXPECT_FALSE(Parse("drag", R"({"ref":"e1","to":"f1e4"})").has_value());
  EXPECT_FALSE(Parse("drag", R"({"ref":"f1e1","to":"f2e4"})").has_value());
  EXPECT_FALSE(Parse("upload", R"({"ref":"e1","files":["report.pdf"]})").has_value());
  EXPECT_EQ(Parse("upload", R"({"ref":"e1","files":["/tmp/a.pdf"]})")->files.size(), 1u);
}

// Every tool that puts input on a page waits wherever click, fill and press would.
TEST(CluAgentRulesTest, EveryInputToolPausesOnSensitivePagesAndTargets) {
  AgentTargetFacts plain;
  plain.label = "Next";
  AgentTargetFacts buy;
  buy.label = "Buy now";
  AgentTargetFacts login;
  login.label = "Next";
  login.form_password = true;
  AgentPageFacts password;
  password.password_field = true;
  const GURL page("https://example.com/a");
  for (const char* tool : {"click", "hover", "scroll", "fill", "type", "select", "press", "drag", "upload"}) {
    EXPECT_TRUE(IsAgentActionTool(tool)) << tool;
    AgentAction action;
    action.tool = tool;
    action.ref = "e1";
    action.text = "a";
    EXPECT_EQ(ClassifyAgentStep(GURL("https://shop.example/checkout"), {}, action, &plain, nullptr), AgentPause::kPurchase) << tool;
    EXPECT_EQ(ClassifyAgentStep(GURL("https://www.chase.com/"), {}, action, &plain, nullptr), AgentPause::kBank) << tool;
    EXPECT_EQ(ClassifyAgentStep(page, password, action, &plain, nullptr), AgentPause::kSignIn) << tool;
    EXPECT_EQ(ClassifyAgentStep(page, {}, action, &buy, nullptr), AgentPause::kPurchase) << tool;
    EXPECT_EQ(ClassifyAgentStep(page, {}, action, &login, nullptr), AgentPause::kSignIn) << tool;
    // An upload always waits for the person to allow the files.
    EXPECT_EQ(ClassifyAgentStep(page, {}, action, &plain, nullptr),
              std::string_view(tool) == "upload" ? AgentPause::kUpload : AgentPause::kNone)
        << tool;
  }
  // The page itself scrolls with no ref, and still waits there.
  AgentAction scroll;
  scroll.tool = "scroll";
  EXPECT_EQ(ClassifyAgentStep(GURL("https://example.com/login"), {}, scroll, nullptr, nullptr), AgentPause::kSignIn);
  EXPECT_EQ(ClassifyAgentStep(page, {}, scroll, nullptr, nullptr), AgentPause::kNone);
  // A drag waits for what it drops on as well.
  AgentAction drag;
  drag.tool = "drag";
  EXPECT_EQ(ClassifyAgentStep(page, {}, drag, &plain, &buy), AgentPause::kPurchase);
}

TEST(CluAgentRulesTest, EnterCountsHoweverItIsSent) {
  AgentTargetFacts coupon;
  coupon.label = "Coupon";
  coupon.implicit_submit = true;
  coupon.submit_label = "Place order";
  AgentAction action;
  action.ref = "e2";
  const GURL page("https://shop.example/a");
  for (const auto& [tool, text] : std::vector<std::pair<std::string, std::string>>{
           {"press", "Enter"}, {"press", "Shift+Enter"}, {"press", "Meta+Enter"}, {"type", "SAVE\n"}}) {
    action.tool = tool;
    action.text = text;
    EXPECT_EQ(ClassifyAgentStep(page, {}, action, &coupon, nullptr), AgentPause::kPurchase) << tool << text;
    EXPECT_NE(AgentActionText(action, &coupon, nullptr, page).find("which submits \"Place order\""), std::string::npos)
        << tool << text;
  }
  action.tool = "type";
  action.text = "SAVE10";
  EXPECT_EQ(ClassifyAgentStep(page, {}, action, &coupon, nullptr), AgentPause::kNone);
  // The card never shows what would be typed.
  EXPECT_EQ(AgentActionText(action, &coupon, nullptr, page), "type in \"Coupon\" (e2) on shop.example");
}

TEST(CluAgentRulesTest, CardsNameWhatAnActionDoes) {
  AgentTargetFacts card;
  card.label = "Card";
  AgentTargetFacts done;
  done.label = "Done";
  const GURL page("https://board.example/");
  EXPECT_EQ(AgentActionText(*Parse("drag", R"({"ref":"e1","to":"e5"})"), &card, &done, page),
            "drag \"Card\" (e1) to \"Done\" (e5) on board.example");
  EXPECT_EQ(AgentActionText(*Parse("click", R"({"ref":"e1","button":"right"})"), &card, nullptr, page),
            "right-click \"Card\" (e1) on board.example");
  EXPECT_EQ(AgentActionText(*Parse("click", R"({"ref":"e1","count":2})"), &card, nullptr, page),
            "double-click \"Card\" (e1) on board.example");
  EXPECT_EQ(AgentActionText(*Parse("scroll", R"({"direction":"down"})"), nullptr, nullptr, page), "scroll down on board.example");
  EXPECT_EQ(AgentActionText(*Parse("upload", R"({"ref":"e1","files":["/tmp/cv.pdf"]})"), &card, nullptr, page),
            "give cv.pdf (tmp) to \"Card\" (e1) on board.example");
}

TEST(CluAgentRulesTest, DialogsWaitWhereActionsDo) {
  const GURL page("https://example.com/a");
  const std::string order = "Place this order for $49?";
  const std::string leave = "Delete the draft?";
  EXPECT_EQ(ClassifyAgentDialog(page, {}, &leave, true), AgentPause::kNone);
  EXPECT_EQ(ClassifyAgentDialog(page, {}, &order, true), AgentPause::kPurchase);
  EXPECT_EQ(ClassifyAgentDialog(page, {}, &order, false), AgentPause::kNone);
  EXPECT_EQ(ClassifyAgentDialog(GURL("https://www.chase.com/"), {}, &leave, true), AgentPause::kBank);
  // Words Rio couldn't read are for the person.
  EXPECT_EQ(ClassifyAgentDialog(page, {}, nullptr, true), AgentPause::kPurchase);
}

TEST(CluAgentRulesTest, SelectorsNeverAskForAValue) {
  for (const char* ok : {"button", "#save", ".row.done", "main > ul li", "[role=\"status\"]", "[data-testid='saved']",
                         "button[disabled]", "a[aria-label^=\"Next\"]", "h1, h2"}) {
    EXPECT_TRUE(IsAgentSelector(ok)) << ok;
  }
  for (const char* bad : {"", "input[value^=\"a\"]", "input:checked", "input:valid", "[\\76 alue]", "[role=\"a\\\"b\"]",
                          "[role=status]", "[role", "[data-value=\"1\"]", "a{}", "input:not([value])"}) {
    EXPECT_FALSE(IsAgentSelector(bad)) << bad;
  }
}

TEST(CluAgentRulesTest, KnownAgentsNameTheirApp) {
  using Ids = std::vector<std::string_view>;
  const Ids claude = {"com.anthropic.claudefordesktop"};
  EXPECT_EQ(AgentAppBundleIds("Claude"), claude);
  EXPECT_EQ(AgentAppBundleIds("Claude Code"), claude);
  EXPECT_EQ(AgentAppBundleIds("claude-code"), claude);
  EXPECT_EQ(AgentAppBundleIds("claude-ai"), claude);
  EXPECT_EQ(AgentAppBundleIds("Codex"), (Ids{"com.openai.codex", "com.openai.chat"}));
  EXPECT_EQ(AgentAppBundleIds("codex-mcp-client"), (Ids{"com.openai.codex", "com.openai.chat"}));
  EXPECT_EQ(AgentAppBundleIds("ChatGPT"), (Ids{"com.openai.chat", "com.openai.codex"}));
  EXPECT_EQ(AgentAppBundleIds("openai-mcp"), (Ids{"com.openai.chat", "com.openai.codex"}));
  EXPECT_EQ(AgentAppBundleIds("cursor-vscode"), Ids{"com.todesktop.230313mzl4w4u92"});
  EXPECT_EQ(AgentAppBundleIds("Cursor"), Ids{"com.todesktop.230313mzl4w4u92"});
  // Only the first word counts: a name that merely mentions an agent gets no one's icon.
  EXPECT_TRUE(AgentAppBundleIds("Claudette").empty());
  EXPECT_TRUE(AgentAppBundleIds("My Claude helper").empty());
  EXPECT_TRUE(AgentAppBundleIds("An agent").empty());
  EXPECT_TRUE(AgentAppBundleIds("Terminal").empty());
  EXPECT_TRUE(AgentAppBundleIds("").empty());
}

TEST(CluAgentRulesTest, IconIsABoundedPng) {
  std::vector<uint8_t> png = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 13};
  EXPECT_TRUE(IsAgentIconPng(png));
  EXPECT_EQ(AgentIconDataUrl(png), "data:image/png;base64,iVBORw0KGgoAAAAN");
  // The signature alone, a JPEG, an empty buffer and one byte too many are refused.
  EXPECT_FALSE(IsAgentIconPng(base::span(png).first(8u)));
  EXPECT_FALSE(IsAgentIconPng(std::vector<uint8_t>{0xff, 0xd8, 0xff, 0xe0, 0, 0x10, 0x4a, 0x46, 0x49, 0x46}));
  EXPECT_FALSE(IsAgentIconPng({}));
  EXPECT_EQ(AgentIconDataUrl({}), "");
  png.resize(kAgentIconMaxBytes);
  EXPECT_TRUE(IsAgentIconPng(png));
  png.push_back(0);
  EXPECT_FALSE(IsAgentIconPng(png));
  EXPECT_EQ(AgentIconDataUrl(png), "");
}

TEST(CluAgentRulesTest, TopLevelAppBundles) {
  EXPECT_TRUE(IsTopLevelAppBundle("/Applications/Cursor.app"));
  EXPECT_TRUE(IsTopLevelAppBundle("/System/Applications/Utilities/Terminal.app/"));
  EXPECT_FALSE(IsTopLevelAppBundle("/Applications/Cursor.app/Contents/Frameworks/Cursor Helper (Plugin).app"));
  EXPECT_FALSE(IsTopLevelAppBundle(
      "/opt/homebrew/Cellar/python@3.15/3.15.2/Frameworks/Python.framework/Versions/3.15/Resources/Python.app"));
  EXPECT_FALSE(IsTopLevelAppBundle("/usr/local/bin/node"));
  EXPECT_FALSE(IsTopLevelAppBundle(".app"));
  EXPECT_FALSE(IsTopLevelAppBundle(""));
}

TEST(CluAgentRulesTest, PeerWalksUpToTheFirstApp) {
  // launchd 1 > Terminal 100 > zsh 200 > node 300 > rio 400; Rio is 50, launched by launchd.
  const std::map<int, int> parents = {{100, 1}, {200, 100}, {300, 200}, {400, 300}, {50, 1}};
  const std::set<int> apps = {100, 50};
  auto parent = [&](int pid) {
    auto it = parents.find(pid);
    return it == parents.end() ? -1 : it->second;
  };
  auto has_app = [&](int pid) { return apps.contains(pid); };
  EXPECT_EQ(AgentAppProcess(400, 50, parent, has_app), 100);
  EXPECT_EQ(AgentAppProcess(100, 50, parent, has_app), 100);
  // A process that is gone, launchd itself, and none at all.
  EXPECT_EQ(AgentAppProcess(999, 50, parent, has_app), std::nullopt);
  EXPECT_EQ(AgentAppProcess(1, 50, parent, has_app), std::nullopt);
  EXPECT_EQ(AgentAppProcess(0, 50, parent, has_app), std::nullopt);
  // An agent Rio started itself never wears Rio's icon.
  const std::map<int, int> under_rio = {{60, 50}, {50, 1}};
  auto rio_parent = [&](int pid) { return under_rio.contains(pid) ? under_rio.at(pid) : -1; };
  EXPECT_EQ(AgentAppProcess(60, 50, rio_parent, has_app), std::nullopt);
  // A loop and a chain longer than kMaxAgentProcessDepth end with none.
  EXPECT_EQ(AgentAppProcess(7, 50, [](int pid) { return pid == 7 ? 8 : 7; }, [](int) { return false; }),
            std::nullopt);
  EXPECT_EQ(AgentAppProcess(1000, 50, [](int pid) { return pid + 1; },
                            [](int pid) { return pid == 1000 + kMaxAgentProcessDepth; }),
            std::nullopt);
  EXPECT_EQ(AgentAppProcess(1000, 50, [](int pid) { return pid + 1; },
                            [](int pid) { return pid == 1000 + kMaxAgentProcessDepth - 1; }),
            1000 + kMaxAgentProcessDepth - 1);
}

TEST(CluAgentRulesTest, OnlyAVerifiedSignerNamesAnAppToAlwaysAllow) {
  constexpr char kTeam[] = "Q6L2SF6YDW";
  constexpr char kClaude[] = "com.anthropic.claudefordesktop";
  const std::optional<AgentVerifiedApp> claude =
      VerifyAgentApp(AgentAppSigner::kDeveloperId, kTeam, kClaude, kClaude, "Claude");
  ASSERT_TRUE(claude);
  EXPECT_EQ(*claude, (AgentVerifiedApp{kTeam, kClaude, "Claude"}));
  EXPECT_TRUE(VerifyAgentApp(AgentAppSigner::kAppStore, kTeam, kClaude, kClaude, "Claude"));
  // Apple's own apps have no Team ID.
  const std::optional<AgentVerifiedApp> terminal =
      VerifyAgentApp(AgentAppSigner::kApple, "", "com.apple.Terminal", "com.apple.Terminal", "Terminal");
  ASSERT_TRUE(terminal);
  EXPECT_EQ(terminal->team_id, kAgentAppleTeam);
  // Ad hoc, unsigned or a development certificate; no readable team; a signature for another bundle id.
  EXPECT_FALSE(VerifyAgentApp(AgentAppSigner::kNone, kTeam, kClaude, kClaude, "Claude"));
  EXPECT_FALSE(VerifyAgentApp(AgentAppSigner::kDeveloperId, "", kClaude, kClaude, "Claude"));
  EXPECT_FALSE(VerifyAgentApp(AgentAppSigner::kDeveloperId, "apple", kClaude, kClaude, "Claude"));
  EXPECT_FALSE(VerifyAgentApp(AgentAppSigner::kAppStore, "short", kClaude, kClaude, "Claude"));
  EXPECT_FALSE(VerifyAgentApp(AgentAppSigner::kDeveloperId, kTeam, "com.other.app", kClaude, "Claude"));
  EXPECT_FALSE(VerifyAgentApp(AgentAppSigner::kDeveloperId, kTeam, "a\" or \"b", "a\" or \"b", "Claude"));
  // A name that is missing or carries control characters is never shown as written.
  EXPECT_EQ(VerifyAgentApp(AgentAppSigner::kDeveloperId, kTeam, kClaude, kClaude, "")->name, kClaude);
  EXPECT_EQ(VerifyAgentApp(AgentAppSigner::kDeveloperId, kTeam, kClaude, kClaude, "Cl\naude")->name, "Claude");
}

TEST(CluAgentRulesTest, ASavedAlwaysRowIsCheckedAsItIsRead) {
  auto row = [](std::string_view team, std::string_view bundle) {
    return base::DictValue().Set("teamId", team).Set("bundleId", bundle).Set("name", "Claude");
  };
  EXPECT_TRUE(AgentAlwaysAppFrom(row("Q6L2SF6YDW", "com.anthropic.claudefordesktop")));
  EXPECT_TRUE(AgentAlwaysAppFrom(row(kAgentAppleTeam, "com.apple.Terminal")));
  EXPECT_FALSE(AgentAlwaysAppFrom(row("not a team", "com.apple.Terminal")));
  EXPECT_FALSE(AgentAlwaysAppFrom(row("Q6L2SF6YDW", "/Applications/Claude.app")));
  EXPECT_FALSE(AgentAlwaysAppFrom(row("Q6L2SF6YDW", "")));
  EXPECT_FALSE(AgentAlwaysAppFrom(base::DictValue().Set("teamId", "Q6L2SF6YDW")));
}

// An app's Always allow covers only a request its own code made: any process can have Terminal run a
// script, and Claude Code started from Terminal is not Terminal's request.
TEST(CluAgentRulesTest, AnAppIsCreditedOnlyForItsOwnRequest) {
  const AgentVerifiedApp terminal{kAgentAppleTeam, "com.apple.Terminal", "Terminal"};
  const AgentVerifiedApp claude{"Q6L2SF6YDW", "com.anthropic.claudefordesktop", "Claude"};
  constexpr char kTerminal[] = "/System/Applications/Utilities/Terminal.app";
  constexpr char kClaudeApp[] = "/Applications/Claude.app";
  // Programs Terminal runs: a shell, Apple's python, a Homebrew python, Claude Code, another team's tool.
  EXPECT_FALSE(AgentAppMadeRequest(terminal, kTerminal, "/bin/zsh", "apple:com.apple.zsh"));
  EXPECT_FALSE(AgentAppMadeRequest(terminal, kTerminal, "/usr/bin/python3", "apple:com.apple.python3"));
  EXPECT_FALSE(AgentAppMadeRequest(terminal, kTerminal, "/opt/homebrew/bin/python3.13", "cdhash:ab12"));
  EXPECT_FALSE(AgentAppMadeRequest(terminal, kTerminal, "/Users/me/.local/bin/claude",
                                   "team:Q6L2SF6YDW/com.anthropic.claude"));
  // "apple:" names Apple's code, not the app's team: Apple's tools outside Terminal's bundle are not Terminal.
  EXPECT_FALSE(AgentAppMadeRequest(terminal, kTerminal, "/usr/bin/osascript", "apple:com.apple.osascript"));
  // A bundle that only starts with the app's path is another app.
  EXPECT_FALSE(AgentAppMadeRequest(terminal, kTerminal, "/System/Applications/Utilities/Terminal.app2/x",
                                   "apple:com.apple.x"));
  // Terminal's own code.
  EXPECT_TRUE(AgentAppMadeRequest(terminal, kTerminal, kTerminal, "apple:com.apple.Terminal"));
  EXPECT_TRUE(AgentAppMadeRequest(terminal, std::string(kTerminal) + "/", kTerminal, "apple:com.apple.Terminal"));
  // Claude.app's own helper, and Claude Code its team signs outside the bundle.
  EXPECT_TRUE(AgentAppMadeRequest(claude, kClaudeApp, "/Applications/Claude.app/Contents/Helpers/agent",
                                  "cdhash:9a10"));
  EXPECT_TRUE(AgentAppMadeRequest(claude, kClaudeApp,
                                  "/Users/me/Library/Application Support/Claude/claude-code/2.1/claude",
                                  "team:Q6L2SF6YDW/com.anthropic.claude"));
  // A script, shell or another team's program Claude runs is not Claude's request.
  EXPECT_FALSE(AgentAppMadeRequest(claude, kClaudeApp, "/bin/zsh", "apple:com.apple.zsh"));
  EXPECT_FALSE(AgentAppMadeRequest(claude, kClaudeApp, "/opt/homebrew/bin/node", "cdhash:77aa"));
  EXPECT_FALSE(AgentAppMadeRequest(claude, kClaudeApp, "/usr/local/bin/tool", "team:ABCDE12345/com.other.tool"));
  // A team prefix must match the whole team.
  EXPECT_FALSE(AgentAppMadeRequest(claude, kClaudeApp, "/tmp/x", "team:Q6L2SF6YDWX/com.other"));
  // Nothing read: no credit.
  EXPECT_FALSE(AgentAppMadeRequest(claude, kClaudeApp, "", "team:Q6L2SF6YDW/com.anthropic.claude"));
  EXPECT_FALSE(AgentAppMadeRequest(claude, kClaudeApp, "/Applications/Claude.app/Contents/MacOS/Claude", ""));
  EXPECT_FALSE(AgentAppMadeRequest(terminal, "", kTerminal, "apple:com.apple.Terminal"));
}

// An app's main executable another process runs as a plain program is no request of that app. The
// speaking program is never its own owner, and an app started to run a script in its place (ELECTRON_RUN_AS_NODE)
// owns nothing, so a program it starts can't use its Always allow either.
TEST(CluAgentRulesTest, OnlyAnAppAboveTheSpeakerThatRunsAsItselfOwnsTheRequest) {
  constexpr char kCursor[] = "/Applications/Cursor.app";
  int reads = 0;
  auto env = [&](std::vector<std::string> vars) {
    return [&reads, vars]() -> std::optional<std::vector<std::string>> {
      ++reads;
      return vars;
    };
  };
  const std::vector<std::string> plain = {"HOME=/Users/me", "PATH=/usr/bin:/bin"};
  // `ELECTRON_RUN_AS_NODE=1 /Applications/Cursor.app/Contents/MacOS/Cursor x.js` speaking: not its own owner.
  EXPECT_EQ(AgentOwnerStepOf(kCursor, /*above_speaker=*/false, env(plain)), AgentOwnerStep::kWalkOn);
  // Not an app, or a helper app inside one: the walk goes on, and no environment is read.
  EXPECT_EQ(AgentOwnerStepOf("/usr/local/bin/node", true, env(plain)), AgentOwnerStep::kWalkOn);
  EXPECT_EQ(AgentOwnerStepOf("/Applications/Cursor.app/Contents/Frameworks/Cursor Helper (Plugin).app", true,
                             env(plain)),
            AgentOwnerStep::kWalkOn);
  EXPECT_EQ(reads, 0);
  // The app that started the speaker, as launched.
  EXPECT_EQ(AgentOwnerStepOf(kCursor, true, env(plain)), AgentOwnerStep::kOwner);
  EXPECT_EQ(AgentOwnerStepOf(kCursor, true, env({"ELECTRON_RUN_AS_NODE=", "HOME=/Users/me"})), AgentOwnerStep::kOwner);
  EXPECT_EQ(AgentOwnerStepOf(kCursor, true, env({"MY_ELECTRON_RUN_AS_NODE=1"})), AgentOwnerStep::kOwner);
  // The app's binary run as Node by another process (directly or through `open --env`), above a program it started.
  EXPECT_EQ(AgentOwnerStepOf(kCursor, true, env({"HOME=/Users/me", "ELECTRON_RUN_AS_NODE=1"})),
            AgentOwnerStep::kNoOwner);
  // Its environment unreadable: no owner.
  EXPECT_EQ(AgentOwnerStepOf(kCursor, true, [] { return std::optional<std::vector<std::string>>(); }),
            AgentOwnerStep::kNoOwner);
}

// No page is plain enough for a download without a yes.
TEST(CluAgentRulesTest, ADownloadAlwaysWaits) {
  EXPECT_EQ(ClassifyAgentDownload(GURL("https://news.example/today"), AgentPageFacts()), AgentPause::kDownload);
  EXPECT_EQ(AgentPauseName(AgentPause::kDownload), "download");
  AgentPageFacts login;
  login.password_field = true;
  EXPECT_EQ(ClassifyAgentDownload(GURL("https://news.example/today"), login), AgentPause::kSignIn);
}

// The user allows files by their names, and some they are never asked about.
TEST(CluAgentRulesTest, UploadsNameTheirFilesAndKeepKeysOut) {
  constexpr char kHome[] = "/Users/me";
  EXPECT_EQ(AgentUploadProblem("/Users/me/Documents/cv.pdf", kHome), "");
  EXPECT_EQ(AgentUploadProblem("/Users/me/Library/Mobile Documents/com~apple~CloudDocs/cv.pdf", kHome), "");
  EXPECT_EQ(AgentUploadProblem("/Users/me/Library/CloudStorage/Drive/cv.pdf", kHome), "");
  for (const char* path : {"/Users/me/.ssh/id_ed25519", "/Users/me/project/.env", "/Users/me/.aws/credentials",
                           "/Users/me/Library/Keychains/login.keychain-db", "/Users/me/library/Cookies/x",
                           // The same folder through the data volume, and the Libraries of the Mac and of other users.
                           "/System/Volumes/Data/Users/me/Library/Keychains/login.keychain-db",
                           "/system/volumes/data/users/me/library/Cookies/x", "/Library/Keychains/System.keychain",
                           "/System/Volumes/Data/Library/Keychains/System.keychain", "/System/Library/Keychains/x",
                           "/Users/you/Library/Cookies/x", "/Users/you/Library/CloudStorage/Drive/cv.pdf"}) {
    EXPECT_NE(AgentUploadProblem(path, kHome), "") << path;
  }
  EXPECT_NE(AgentUploadProblem("/Users/me/Library/Cookies/x", "/System/Volumes/Data/Users/me/"), "");
  for (const char* path : {"/System/Volumes/Data/Users/me/Documents/cv.pdf", "/Users/me/Documents/Library/cv.pdf",
                           "/System/Volumes/Data/Users/me/Library/CloudStorage/Drive/cv.pdf", "/Volumes/Library/cv.pdf",
                           "/Users/me/Library.pdf"}) {
    EXPECT_EQ(AgentUploadProblem(path, kHome), "") << path;
  }
  EXPECT_NE(AgentUploadProblem("/tmp/a", ""), "");
  EXPECT_EQ(AgentFilesText({"/Users/me/Documents/cv.pdf", "/a.png"}), "cv.pdf (Documents), a.png");
}

base::expected<AgentView, std::string> View(std::string_view json) {
  return ParseAgentView(*base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC));
}

TEST(CluAgentRulesTest, AnotherSizeAndSchemeAreBounded) {
  EXPECT_EQ(AgentViewText(*View(R"({"width":390,"height":844.0,"phone":true,"scheme":"dark"})")),
            "390 by 844 as on a phone, dark.");
  EXPECT_EQ(AgentViewText(*View(R"({"width":1200})")), "1200 wide.");
  EXPECT_EQ(AgentViewText(*View(R"({"scheme":"light"})")), "light.");
  EXPECT_EQ(AgentViewText(*View(R"({"reset":true})")), "As its tab again.");
  for (const char* wrong :
       {"{}", R"({"height":800})", R"({"phone":true,"scheme":"dark"})", R"({"width":10})", R"({"width":1e9})",
        R"({"width":500,"height":-1})"}) {
    EXPECT_FALSE(View(wrong).has_value()) << wrong;
  }
}

}  // namespace
}  // namespace clu
