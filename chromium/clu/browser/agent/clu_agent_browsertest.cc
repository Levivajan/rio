// Copyright 2026 The Rio Authors. All rights reserved.

// Let agents use Rio (beta.agentControl): the switch opens and closes the socket, the first
// call into a space waits for the approval sheet, an approval belongs to the app that asked, Stop lets go, a sign-in
// page or Enter in a checkout form pauses for a click on that exact action, and state.agent carries all of it to the
// frame.

#include <unistd.h>

#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/base_paths.h"
#include "base/environment.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/path_service.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "clu/browser/agent/clu_agent_capture.h"
#include "clu/browser/agent/clu_agent_controller.h"
#include "clu/browser/agent/clu_agent_peer.h"
#include "clu/browser/agent/clu_agent_rules.h"
#include "clu/browser/agent/clu_agent_sessions.h"
#include "clu/browser/agent/clu_agent_tabs.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/model/clu_containers.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/download/public/common/download_item.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/base_window.h"
#include "ui/gfx/codec/png_codec.h"

namespace clu {
namespace {

std::unique_ptr<net::test_server::HttpResponse> Pages(const net::test_server::HttpRequest& request) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_content_type("text/html");
  if (request.relative_url == "/dp/B0") {
    // A product page: no checkout word in the URL and no card field, only the buy button.
    response->set_content("<title>Product</title><button onclick=\"document.title='bought'\">Buy Now</button>");
  } else if (request.relative_url == "/product/42") {
    // A one-click order form with no card or password field: Enter on the Quantity select submits it through Buy now.
    response->set_content(
        "<title>Product</title><form action=\"/product/42\" onsubmit=\"document.title='ordered';return false\">"
        "<select aria-label=Quantity><option>1</option><option>2</option></select>"
        "<button>Buy now</button></form>");
  } else if (request.relative_url == "/two") {
    // Two buttons, the first one buys.
    response->set_content(
        "<title>Two</title><button id=buy onclick=\"document.title='bought'\">Buy Now</button>"
        "<button id=other onclick=\"document.title='other'\">Other</button>");
  } else if (request.relative_url == "/menu") {
    // A menu built on pointerdown that needs a trusted click with user activation.
    response->set_content(
        "<title>Menu</title><button id=m>Open menu</button><script>let down = false;"
        "m.onpointerdown = (e) => { down = e.isTrusted };"
        "m.onclick = (e) => { document.title = down && e.isTrusted && navigator.userActivation.isActive ? "
        "'trusted' : 'untrusted' };</script>");
  } else if (request.relative_url == "/keys") {
    response->set_content(
        "<title>Keys</title><form action=/sent><input id=a><input id=b><textarea id=t></textarea></form>");
  } else if (request.relative_url == "/cjk") {
    // 41 three-byte characters: byte 120 falls inside the 40th.
    std::string title;
    for (int i = 0; i < 41; ++i) {
      title += "\xE6\x97\xA5";
    }
    response->set_content(base::StrCat({"<meta charset=utf-8><title>", title, "</title>"}));
  } else if (request.relative_url == "/shop") {
    // No checkout word in the URL, no card field, no buy label on the first form: only where it posts.
    response->set_content(
        "<title>Shop</title><form action=/order/place><input id=coupon placeholder=Coupon><button>Apply</button></form>"
        "<form action=/next><input id=tip><button>Pay now</button></form>");
  } else if (request.relative_url == "/coupon") {
    response->set_content(
        "<title>Coupon</title><form id=f action=/coupon/apply><input id=coupon placeholder=Coupon>"
        "<button id=apply>Apply coupon</button></form>");
  } else if (request.relative_url == "/accounts") {
    // Text a snapshot never showed: a heading, a table, and a field whose value stays private. The green background
    // tells this page's capture from any other's.
    response->set_content(
        "<title>Accounts</title><body style=background:#20a060><h1>Accounts</h1><table><tr><th>Name</th><th>Balance</th></tr>"
        "<tr><td><a href=/next>Checking</a></td><td>$1,204.10</td></tr></table>"
        "<input id=q aria-label=Search value=private-draft>");
  } else if (request.relative_url == "/tools") {
    // Something for each tool: a list, an editor, a button that asks, one that opens a tab, a file field, console lines.
    // An inline handler finds document.open and document.URL before the window's.
    response->set_content(
        "<title>Tools</title><select id=s aria-label=Size><option>Small</option><option>Large</option></select>"
        "<div id=ed contenteditable role=textbox aria-label=Note></div>"
        "<button onclick=\"document.title=confirm('Delete the draft?')?'yes':'no'\">Delete</button>"
        "<button onclick=\"window.open('/next')\">Details</button>"
        "<input id=f type=file aria-label=Resume onchange=\"document.title='file '+this.files[0].name\">"
        "<button onmouseover=\"document.title='over'\">Menu</button>"
        "<button onclick=\"window.open('/next?code=abc123secret')\">Sign up</button><a href='/reset?token=abc123secret'>Reset</a>"
        "<script>console.error('broken token=abc123secret');fetch('/api?api_key=abc123secret')</script>");
  } else if (request.relative_url == "/family") {
    // A page with a frame of its own site on another origin, and one from another site.
    response->set_content(
        "<title>Family</title><button onclick=\"document.title='saved'\">Save</button><script>"
        "for (const at of ['id.site.test', 'other.test']) { const f = document.createElement('iframe');"
        "f.src = '//' + at + ':' + location.port + (at === 'other.test' ? '/accounts' : '/login');"
        "document.body.append(f); }</script>");
  } else if (request.relative_url == "/widgets") {
    // A page with a frame of its own site on another origin that holds no form to sign in with.
    response->set_content(
        "<title>Widgets</title><button onclick=\"document.title='page'\">Outside</button><script>"
        "const f = document.createElement('iframe'); f.style = 'margin: 90px 0 0 60px; border: 7px solid';"
        "f.src = '//id.site.test:' + location.port + '/widget'; document.body.append(f);"
        "onmessage = (e) => { document.title = e.data; };</script>");
  } else if (request.relative_url == "/widget") {
    response->set_content(
        "<input id=q aria-label=Search oninput=\"parent.postMessage('typed ' + this.value, '*')\">"
        "<button onclick=\"parent.postMessage('pressed', '*')\">Press</button>"
        "<button id=box style='touch-action:none'>Box</button><button id=bin>Bin</button><script>"
        "let held = false; box.onmousedown = () => { held = true; };"
        "bin.onmouseup = () => { if (held) parent.postMessage('dropped', '*'); };</script>");
  } else if (request.relative_url == "/files") {
    // A file each way a page gives one (names Tidy Downloads keeps): a link to it, one that opens a tab for it, and one the page makes itself.
    response->set_content(
        "<title>Files</title><a href=/file>Report</a><a href=/file target=_blank>In a tab</a>"
        "<button onclick=\"const a = document.createElement('a'); a.download = 'q3-export.txt';"
        "a.href = window.URL.createObjectURL(new Blob(['made here'])); a.click();\">Export</button>");
  } else if (request.relative_url == "/file") {
    response->set_content_type("application/octet-stream");
    response->AddCustomHeader("Content-Disposition", "attachment; filename=q3-revenue.txt");
    response->set_content("the report");
  } else if (request.relative_url == "/login") {
    response->set_content(
        "<title>Sign in</title><form><input name=user><input type=password name=pw>"
        "<button type=submit>Sign in</button></form>");
  } else {
    response->set_content(
        "<title>Roadmap</title><a href=/next>Q4 roadmap</a><button onclick=\"document.title='clicked'\">New issue"
        "</button><input id=q placeholder=Search>");
  }
  return response;
}

class CluAgentBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    // A private socket, never the real ~/Library/Application Support/Rio/agent.sock of a Rio running on this Mac.
    ASSERT_TRUE(socket_dir_.CreateUniqueTempDirUnderPath(base::FilePath("/tmp")));
    base::Environment::Create()->SetVar("CLU_AGENT_SOCKET", socket_dir_.GetPath().Append("agent.sock").value());
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(&Pages));
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    CluAgentSessions::Get().ResetForTest();
  }

  void TearDownOnMainThread() override {
    SetSwitch(false);
    CluAgentSessions::Get().ResetForTest();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }

  base::ScopedTempDir socket_dir_;

  void SetSwitch(bool on) { CluAppSettings::Get()->SetGlobal(kAgentControlSettingKey, base::Value(on)); }

  // One line from connection 1 as "Claude Code"; the future gets the answer.
  void Call(const std::string& line, base::test::TestFuture<std::string>& answer) {
    CluAgentController::Get().HandleLine(1, line, answer.GetCallback());
  }

  // One line from `connection`.
  void CallOn(int connection, const std::string& line, base::test::TestFuture<std::string>& answer) {
    CluAgentController::Get().HandleLine(connection, line, answer.GetCallback());
  }

  // `connection` initializes as the rio tool named `client`.
  void InitializeCli(int connection, const std::string& client) {
    base::test::TestFuture<std::string> init;
    CallOn(connection,
           base::StrCat({R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"clientInfo":{"name":")", client,
                         R"("},"rio":{"cli":true}}})"}),
           init);
    ASSERT_NE(init.Get().find("protocolVersion"), std::string::npos);
  }

  // A call that needs no answer from the user, and what it says.
  std::string Ask(const std::string& tool, const std::string& args) {
    base::test::TestFuture<std::string> answer;
    Call(Tool(++last_id_, tool, args), answer);
    return answer.Get();
  }

  // Shows `path` in a new tab and takes the first snapshot of it, letting the session in.
  content::WebContents* Work(const std::string& path) {
    SetSwitch(true);
    Initialize();
    EXPECT_TRUE(window().CreateRow(embedded_test_server()->GetURL(path), std::nullopt, true).has_value());
    content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
    EXPECT_TRUE(content::WaitForLoadStop(page));
    content::WaitForCopyableViewInWebContents(page);
    base::test::TestFuture<std::string> snapshot;
    Call(Tool(++last_id_, "snapshot", "{}"), snapshot);
    Decide(true);
    EXPECT_TRUE(snapshot.Wait());
    return page;
  }

  int last_id_ = 1000;

  // The pause id state.agent shows on `row`; empty for none.
  static std::string PauseId(const std::string& row) {
    const base::DictValue state = CluAgentSessions::Get().StateValue();
    const std::string* id = state.FindStringByDottedPath(base::StrCat({"holds.", row, ".pauseId"}));
    return id ? *id : std::string();
  }

  void Initialize() {
    base::test::TestFuture<std::string> init;
    Call(R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"clientInfo":{"name":"Claude Code"}}})", init);
    ASSERT_NE(init.Get().find("protocolVersion"), std::string::npos);
  }

  std::string Tool(int id, const std::string& name, const std::string& args) {
    return base::StrCat({R"({"jsonrpc":"2.0","id":)", base::NumberToString(id),
                         R"(,"method":"tools/call","params":{"name":")", name, R"(","arguments":)", args, "}}"});
  }

  // Answers the approval sheet's one request.
  void Decide(bool allow) {
    ASSERT_TRUE(base::test::RunUntil([] { return !CluAgentSessions::Get().StateValue().Find("request")->is_none(); }));
    const base::DictValue state = CluAgentSessions::Get().StateValue();
    const std::string id = *state.FindDict("request")->FindString("id");
    ASSERT_TRUE(CluAgentSessions::Get().Decide(id, allow));
  }

  // The color at the middle of a screenshot answer's PNG, or 0 when the answer holds no image.
  static SkColor MiddleColor(const std::string& answer) {
    std::optional<base::Value> parsed = base::JSONReader::Read(answer, base::JSON_PARSE_RFC);
    const base::ListValue* content =
        parsed && parsed->is_dict() ? parsed->GetDict().FindListByDottedPath("result.content") : nullptr;
    if (!content || content->empty() || !content->front().is_dict()) {
      return 0;
    }
    const std::string* data = content->front().GetDict().FindString("data");
    std::string png;
    if (!data || !base::Base64Decode(*data, &png)) {
      return 0;
    }
    const SkBitmap bitmap = gfx::PNGCodec::Decode(base::as_byte_span(png));
    return bitmap.drawsNothing() ? 0 : bitmap.getColor(bitmap.width() / 2, bitmap.height() / 2);
  }
};

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, OffByDefaultWithNoSocket) {
  EXPECT_FALSE(CluAppSettings::Get()->GetBool(kAgentControlSettingKey));
  EXPECT_FALSE(CluAgentController::Get().listening());
  const base::DictValue state = CluAgentSessions::Get().StateValue();
  EXPECT_TRUE(state.Find("request")->is_none());
  EXPECT_TRUE(state.FindDict("holds")->empty());
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, OpenWaitsForApprovalThenRingsTheTabAndStopLetsGo) {
  SetSwitch(true);
  ASSERT_TRUE(base::test::RunUntil([] { return CluAgentController::Get().listening(); }));
  Initialize();
  const GURL url = embedded_test_server()->GetURL("/roadmap");
  const std::string front = window().ActiveRowId();
  base::test::TestFuture<std::string> open;
  Call(Tool(1, "open", base::StrCat({R"({"url":")", url.spec(), R"("})"})), open);
  EXPECT_FALSE(open.IsReady());
  const base::DictValue pending = CluAgentSessions::Get().StateValue();
  const base::DictValue* request = pending.FindDict("request");
  ASSERT_TRUE(request);
  EXPECT_EQ(*request->FindString("client"), "Claude Code");
  EXPECT_EQ(*request->FindString("spaceId"), window().space_id());
  Decide(true);
  ASSERT_NE(open.Get().find("Opened"), std::string::npos);
  // Behind what the user looks at: the tab in front stays.
  EXPECT_EQ(window().ActiveRowId(), front);
  const base::DictValue held = CluAgentSessions::Get().StateValue();
  ASSERT_EQ(held.FindDict("holds")->size(), 1u);
  const std::string row = held.FindDict("holds")->begin()->first;
  EXPECT_EQ(*held.FindDict("holds")->FindDict(row)->FindString("client"), "Claude Code");
  // The frame gets it through state.
  const base::DictValue published = window().CurrentState();
  EXPECT_TRUE(published.FindDictByDottedPath("agent.holds")->contains(row));

  // A second call into the same space asks nothing.
  base::test::TestFuture<std::string> tabs;
  Call(Tool(2, "tabs", "{}"), tabs);
  EXPECT_NE(tabs.Get().find(row), std::string::npos);

  // Stop in the URL pill: the agent lets go and must ask again.
  EXPECT_TRUE(CluAgentSessions::Get().Stop(row));
  EXPECT_TRUE(CluAgentSessions::Get().StateValue().FindDict("holds")->empty());
  base::test::TestFuture<std::string> again;
  Call(Tool(3, "tabs", "{}"), again);
  EXPECT_FALSE(again.IsReady());
  Decide(false);
  EXPECT_NE(again.Get().find("not allowed"), std::string::npos);
}

// The rio tool names itself "Terminal" from any app. An approval belongs to the app that asked: another process's
// "Terminal" gets the sheet again, and the same program connecting again while its session lasts keeps the approval.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, SameNameFromAnotherProcessAsksAgain) {
  SetSwitch(true);
  ASSERT_TRUE(base::test::RunUntil([] { return CluAgentController::Get().listening(); }));
  // Three peers with no app: two runs of the stand-in for an agent's program (one program) and tail (another), each
  // read by its code signature.
  base::FilePath dir;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &dir));
  const std::string program = dir.Append("clu_agent_test_program").value();
  base::Process sleep_a = base::LaunchProcess({program, "/bin/sleep", "60"}, base::LaunchOptions());
  base::Process sleep_b = base::LaunchProcess({program, "/bin/sleep", "60"}, base::LaunchOptions());
  base::Process tail = base::LaunchProcess({"/usr/bin/tail", "-f", "/dev/null"}, base::LaunchOptions());
  ASSERT_TRUE(sleep_a.IsValid() && sleep_b.IsValid() && tail.IsValid());
  const std::string attach = Tool(1, "attach", R"({"space":")" + window().space_id() + R"("})");

  CluAgentController::Get().ConnectionOpened(11, AgentPeerForProcess(sleep_a.Pid()));
  InitializeCli(11, "Terminal");
  base::test::TestFuture<std::string> first;
  CallOn(11, attach, first);
  Decide(true);
  ASSERT_NE(first.Get().find("Attached"), std::string::npos);

  // Another program, the same name: the sheet again, saying who asks and that it is not the one allowed before.
  CluAgentController::Get().ConnectionOpened(12, AgentPeerForProcess(tail.Pid()));
  InitializeCli(12, "Terminal");
  base::test::TestFuture<std::string> other;
  CallOn(12, attach, other);
  EXPECT_FALSE(other.IsReady());
  ASSERT_FALSE(CluAgentSessions::Get().StateValue().Find("request")->is_none());
  {
    const base::DictValue state = CluAgentSessions::Get().StateValue();
    EXPECT_EQ(*state.FindStringByDottedPath("request.from"), "/usr/bin/tail");
    EXPECT_EQ(state.FindBoolByDottedPath("request.newCaller"), true);
  }
  Decide(false);
  EXPECT_NE(other.Get().find("not allowed"), std::string::npos);
  CluAgentController::Get().ConnectionClosed(12);

  // The first program again, on a new connection while its first is open: still allowed, no sheet.
  CluAgentController::Get().ConnectionOpened(13, AgentPeerForProcess(sleep_b.Pid()));
  InitializeCli(13, "Terminal");
  base::test::TestFuture<std::string> again;
  CallOn(13, attach, again);
  ASSERT_TRUE(again.Wait());
  EXPECT_NE(again.Get().find("Attached"), std::string::npos);
  EXPECT_TRUE(CluAgentSessions::Get().StateValue().Find("request")->is_none());
  CluAgentController::Get().ConnectionClosed(13);
  CluAgentController::Get().ConnectionClosed(11);

  // rio.cli from a caller that isn't the rio tool is ignored: its session ended with its last
  // connection. The program's next run is a new session that the Allow remembered for it lets in with no sheet,
  // and tail, refused before, asks again: Don't Allow lasts for one session.
  {
    const base::DictValue state = CluAgentSessions::Get().StateValue();
    for (const base::Value& session : *state.FindList("sessions")) {
      EXPECT_FALSE(session.GetDict().Find("endedAt")->is_none());
    }
  }
  CluAgentController::Get().ConnectionOpened(14, AgentPeerForProcess(sleep_b.Pid()));
  InitializeCli(14, "Terminal");
  base::test::TestFuture<std::string> restarted;
  CallOn(14, attach, restarted);
  ASSERT_TRUE(restarted.Wait());
  EXPECT_NE(restarted.Get().find("Attached"), std::string::npos);
  EXPECT_TRUE(CluAgentSessions::Get().StateValue().Find("request")->is_none());
  CluAgentController::Get().ConnectionClosed(14);
  CluAgentController::Get().ConnectionOpened(15, AgentPeerForProcess(tail.Pid()));
  InitializeCli(15, "Terminal");
  base::test::TestFuture<std::string> refused;
  CallOn(15, attach, refused);
  EXPECT_FALSE(refused.IsReady());
  ASSERT_FALSE(CluAgentSessions::Get().StateValue().Find("request")->is_none());
  Decide(false);
  EXPECT_NE(refused.Get().find("not allowed"), std::string::npos);
  CluAgentController::Get().ConnectionClosed(15);

  for (base::Process* p : {&sleep_a, &sleep_b, &tail}) {
    p->Terminate(0, /*wait=*/true);
  }
}

// The approval sheet and both answers fit the sidebar at its narrowest and widest, with a long program path cut in
// the middle and kept whole in the tooltip (next-1478 verify: Python.app's path pushed Allow and Don't Allow under the
// page, so the sheet couldn't be answered).
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, SheetFitsTheSidebarWithALongProgramPath) {
  SetSwitch(true);
  ASSERT_TRUE(base::test::RunUntil([] { return CluAgentController::Get().listening(); }));
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir dir;
  ASSERT_TRUE(dir.CreateUniqueTempDir());
  const base::FilePath folder = dir.GetPath().Append(
      "Library/Developer/CommandLineTools/Library/Frameworks/Python3.framework/Versions/3.9/Resources/Python.app/"
      "Contents/MacOS");
  ASSERT_TRUE(base::CreateDirectory(folder));
  const base::FilePath program = folder.Append("Python");
  ASSERT_TRUE(base::CopyFile(base::FilePath("/bin/sleep"), program));
  ASSERT_TRUE(base::SetPosixFilePermissions(program, 0755));
  base::Process process = base::LaunchProcess({program.value(), "60"}, base::LaunchOptions());
  ASSERT_TRUE(process.IsValid());
  CluAgentController::Get().ConnectionOpened(31, AgentPeerForProcess(process.Pid()));
  InitializeCli(31, "Terminal");
  base::test::TestFuture<std::string> attach;
  CallOn(31, Tool(1, "attach", R"({"space":")" + window().space_id() + R"("})"), attach);
  ASSERT_TRUE(base::test::RunUntil([] { return !CluAgentSessions::Get().StateValue().Find("request")->is_none(); }));
  // The window publishes the request to its frame, with the switch on.
  ASSERT_TRUE(base::test::RunUntil([&] {
    const base::DictValue state = window().CurrentState();
    const base::Value* request = state.FindByDottedPath("agent.request");
    const base::DictValue* global = state.FindDictByDottedPath("settings.global");
    return request && request->is_dict() && global && global->FindBool(kAgentControlSettingKey) == true;
  }));
  content::WebContents* frame = CluShell::From(browser())->frame_contents();
  ASSERT_TRUE(content::WaitForLoadStop(frame));
  constexpr char kFits[] = R"((() => {
    const sheet = document.querySelector('.clu-sidebar [data-agent="request"]');
    if (!sheet) {
      const bar = document.querySelector('.clu-sidebar');
      return 'no sheet: ' + JSON.stringify({sidebar: !!bar, mode: bar?.dataset.mode, agent: document.querySelectorAll('[data-agent]').length,
                                            text: (bar?.innerText ?? '').slice(-160)});
    }
    const box = sheet.getBoundingClientRect();
    const sidebar = sheet.closest('.clu-sidebar').getBoundingClientRect();
    if (box.left < sidebar.left - 0.5 || box.right > sidebar.right + 0.5 || box.bottom > innerHeight + 0.5) return 'sheet outside the sidebar';
    const out = [...sheet.querySelectorAll('div, button')].filter((el) => {
      const r = el.getBoundingClientRect();
      return r.left < box.left - 0.5 || r.right > box.right + 0.5 || r.bottom > box.bottom + 0.5;
    });
    if (out.length) return 'outside the sheet: ' + out.map((el) => el.textContent.slice(0, 24)).join(' | ');
    const buttons = [...sheet.querySelectorAll('button')].map((b) => b.textContent).join(',');
    if (buttons !== "Don't Allow,Allow") return 'buttons: ' + buttons;
    const from = sheet.querySelector('[data-agent="from"]');
    // Rio names a program inside an app by its app.
    if (!from || !from.title.endsWith('/Resources/Python.app')) return 'title: ' + (from ? from.title : 'none');
    return from.textContent.includes('…') && from.textContent.endsWith('/Python.app') ? 'fits' : 'line: ' + from.textContent;
  })())";
  for (double width : {164.0, 500.0}) {
    CluShell::From(browser())->SetSidebarWidth(width);
    {
      // Short, so a sheet that never fits fails with what it shows instead of at the launcher's timeout.
      base::test::ScopedRunLoopTimeout wait(FROM_HERE, base::Seconds(8));
      std::ignore = base::test::RunUntil([&] { return content::EvalJs(frame, kFits) == "fits"; });
    }
    EXPECT_EQ(content::EvalJs(frame, kFits).ExtractString(), "fits") << width;
  }
  Decide(false);
  EXPECT_NE(attach.Get().find("not allowed"), std::string::npos);
  CluAgentController::Get().ConnectionClosed(31);
  process.Terminate(0, /*wait=*/true);
}

// A caller that never sent initialize is "An agent", and its session ends when its connection closes.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, UninitializedCallerEndsWithItsConnection) {
  SetSwitch(true);
  base::test::TestFuture<std::string> attach;
  CallOn(21, Tool(1, "attach", R"({"space":")" + window().space_id() + R"("})"), attach);
  Decide(true);
  ASSERT_TRUE(attach.Wait());
  const base::DictValue state = CluAgentSessions::Get().StateValue();
  const base::ListValue* sessions = state.FindList("sessions");
  ASSERT_EQ(sessions->size(), 1u);
  EXPECT_EQ(*sessions->front().GetDict().FindString("client"), "An agent");
  CluAgentController::Get().ConnectionClosed(21);
  const base::DictValue after = CluAgentSessions::Get().StateValue();
  EXPECT_FALSE(after.FindList("sessions")->front().GetDict().Find("endedAt")->is_none());
}

// The rio tool speaks for the program that ran it, read through the real socket and the connection's audit token.
// A shell started for one command (-c) only runs it, so the program above it speaks: /usr/bin/time here, an agent's
// own process in use, one caller across its commands whatever shell runs each. A shell running a script file is the
// program, and so is a process that starts rio and then execs into one: each asks for itself.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, RioToolSpeaksForTheProgramThatRanIt) {
  SetSwitch(true);
  ASSERT_TRUE(base::test::RunUntil([] { return CluAgentController::Get().listening(); }));
  base::FilePath dir;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &dir));
  const std::string rio = dir.Append("rio_cli").Append("rio").value();
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir scripts;
  ASSERT_TRUE(scripts.CreateUniqueTempDir());
  const base::FilePath script = scripts.GetPath().Append("tabs.sh");
  const base::FilePath sleeper = scripts.GetPath().Append("sleep.sh");
  ASSERT_TRUE(base::WriteFile(script, rio + " tabs\nexit $?\n"));
  ASSERT_TRUE(base::WriteFile(sleeper, "sleep 3\n"));
  // CLU_AGENT_SOCKET reaches the children from this process's environment.
  // Polls while the UI thread keeps answering rio's lines.
  int code = -1;
  auto exited = [&code](base::Process& process) {
    return base::test::RunUntil([&] {
      base::ScopedAllowBaseSyncPrimitivesForTesting allow;
      return process.WaitForExitWithTimeout(base::TimeDelta(), &code);
    });
  };
  auto from = [] { return *CluAgentSessions::Get().StateValue().FindStringByDottedPath("request.from"); };
  auto asked = [] { return !CluAgentSessions::Get().StateValue().Find("request")->is_none(); };
  // rio from zsh -c and from sh -c, both in one bash -c under time: one caller, one sheet.
  base::Process time = base::LaunchProcess(
      {"/usr/bin/time", "/bin/bash", "-c",
       "/bin/zsh -c '" + rio + " tabs' && /bin/sh -c '" + rio + " tabs; exit $?'"},
      base::LaunchOptions());
  ASSERT_TRUE(time.IsValid());
  ASSERT_TRUE(base::test::RunUntil(asked));
  EXPECT_TRUE(from().starts_with("/usr/bin/time")) << from();
  EXPECT_EQ(*CluAgentSessions::Get().StateValue().FindStringByDottedPath("request.client"), "Terminal");
  Decide(true);
  ASSERT_TRUE(exited(time));
  EXPECT_EQ(code, 0);
  // A script run by bash is its own program: it asks, and the sheet says another program uses the name.
  base::Process by_script = base::LaunchProcess({"/usr/bin/time", "/bin/bash", script.value()}, base::LaunchOptions());
  ASSERT_TRUE(by_script.IsValid());
  ASSERT_TRUE(base::test::RunUntil(asked));
  EXPECT_TRUE(from().starts_with("/bin/bash")) << from();
  EXPECT_EQ(CluAgentSessions::Get().StateValue().FindBoolByDottedPath("request.newCaller"), true);
  Decide(false);
  ASSERT_TRUE(exited(by_script));
  // A process that starts rio and then execs into another program is that program, a new process: here bash running a
  // script again, a new run of the one the user just refused, so it asks again (Don't Allow lasts for one run). Bash
  // backgrounds a subshell that waits, then becomes rio; bash itself execs a script's bash meanwhile.
  base::Process became = base::LaunchProcess(
      {"/usr/bin/time", "/bin/bash", "-c", "(sleep 1; exec " + rio + " tabs) & exec /bin/bash " + sleeper.value()},
      base::LaunchOptions());
  ASSERT_TRUE(became.IsValid());
  ASSERT_TRUE(base::test::RunUntil(asked));
  EXPECT_TRUE(from().starts_with("/bin/bash")) << from();
  Decide(false);
  ASSERT_TRUE(exited(became));
  // A shell is walked past by its code identity, never its name: Apple's zsh copied outside /bin, which /etc/shells
  // doesn't list, is a program like any other, so it is the caller. `; exit $?` keeps zsh from exec'ing rio in its
  // place, as a lone -c command would.
  const base::FilePath zsh = scripts.GetPath().Append("zsh");
  ASSERT_TRUE(base::CopyFile(base::FilePath("/bin/zsh"), zsh));
  ASSERT_TRUE(base::SetPosixFilePermissions(zsh, 0755));
  base::Process copied =
      base::LaunchProcess({"/usr/bin/time", zsh.value(), "-c", rio + " tabs; exit $?"}, base::LaunchOptions());
  ASSERT_TRUE(copied.IsValid());
  ASSERT_TRUE(base::test::RunUntil(asked));
  EXPECT_FALSE(from().starts_with("/usr/bin/time")) << from();
  EXPECT_NE(from().find("/zsh"), std::string::npos) << from();
  Decide(false);
  ASSERT_TRUE(exited(copied));
}

// One long-lived program runs the rio tool 20 times in a row on one tab of one space,
// snapshot, click and fill, each a new rio process and connection, and is run again and again. It asks once and every
// call of every run works after one Allow. Another program asks once; after Don't Allow the rest of that run is refused
// with no sheet, and its next run asks once again. A shell is no agent's program: an Allow from an
// interactive bash stays with that bash, so the next one and a bash script file each ask. Stop asks again next time,
// and deleting the space forgets the answer.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ALoopingScriptAsksOnceForItsRioCalls) {
  SetSwitch(true);
  ASSERT_TRUE(base::test::RunUntil([] { return CluAgentController::Get().listening(); }));
  base::expected<std::string, SpacesError> work =
      space_actions::CreateSpace(&window(), std::string("Work"), std::nullopt, std::nullopt, std::nullopt);
  ASSERT_TRUE(work.has_value());
  ASSERT_TRUE(base::test::RunUntil([&] { return window().space_id() == work.value(); }));
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/roadmap"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  content::WaitForCopyableViewInWebContents(page);
  const std::string tab = window().ActiveRowId();

  base::FilePath dir;
  ASSERT_TRUE(base::PathService::Get(base::DIR_EXE, &dir));
  const std::string rio = dir.Append("rio_cli").Append("rio").value();
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir scripts;
  ASSERT_TRUE(scripts.CreateUniqueTempDir());
  const base::FilePath loop = scripts.GetPath().Append("loop.sh");
  const base::FilePath log = scripts.GetPath().Append("rio.log");
  const base::FilePath count = scripts.GetPath().Append("count");
  const base::FilePath go = scripts.GetPath().Append("go");
  // loop.sh <calls> [<go file>]: runs rio <calls> times, cycling snapshot, click and fill, writes how many worked to
  // the count file, then waits for the go file, if given, before it exits.
  ASSERT_TRUE(base::WriteFile(
      loop, base::StrCat({"ok=0; i=0\nwhile [ $i -lt $1 ]; do\n  case $((i % 3)) in\n    0) ", rio, " snapshot ", tab,
                          " ;;\n    1) ", rio, " click e2 --tab ", tab, " ;;\n    *) ", rio, " fill e3 n$i --tab ", tab,
                          " ;;\n  esac >> ", log.value(), " 2>&1 && ok=$((ok + 1))\n  i=$((i + 1))\ndone\necho $ok > ",
                          count.value(), "\nif [ -n \"$2\" ]; then while [ ! -e \"$2\" ]; do sleep 0.1; done; fi\n"})));
  // The agent's program, which runs the script through a shell started for that one command, as an agent's Bash tool
  // does: agent(<calls>) is its command line.
  const std::string program = dir.Append("clu_agent_test_program").value();
  auto agent = [&](int calls) {
    return std::vector<std::string>{program, "/bin/bash", "-c", ". " + loop.value(), "loop",
                                    base::NumberToString(calls)};
  };
  // Another program: Apple's zsh copied outside /bin runs the same script.
  const base::FilePath zsh = scripts.GetPath().Append("zsh");
  ASSERT_TRUE(base::CopyFile(base::FilePath("/bin/zsh"), zsh));
  ASSERT_TRUE(base::SetPosixFilePermissions(zsh, 0755));
  // What the user types into an interactive bash: the script, 3 calls.
  const base::FilePath typed = scripts.GetPath().Append("typed");
  ASSERT_TRUE(base::WriteFile(typed, ". " + loop.value() + " 3\n"));

  // Runs `argv` to its end, its input read from `input` when given, answering every sheet with `allow`. Returns the
  // sheets it raised and how many of its rio calls worked.
  auto run = [&](const std::vector<std::string>& argv, bool allow, const base::FilePath& input = base::FilePath()) {
    std::ignore = base::DeleteFile(count);
    const std::string shell = argv.front();
    base::LaunchOptions options;
    base::File in;
    if (!input.empty()) {
      in = base::File(input, base::File::FLAG_OPEN | base::File::FLAG_READ);
      EXPECT_TRUE(in.IsValid());
      options.fds_to_remap.emplace_back(in.GetPlatformFile(), STDIN_FILENO);
    }
    base::Process process = base::LaunchProcess(argv, options);
    EXPECT_TRUE(process.IsValid());
    std::set<std::string> sheets;
    int code = -1;
    base::test::ScopedRunLoopTimeout wait(FROM_HERE, base::Seconds(120));
    EXPECT_TRUE(base::test::RunUntil([&] {
      const base::DictValue state = CluAgentSessions::Get().StateValue();
      if (const base::DictValue* request = state.FindDict("request")) {
        const std::string id = *request->FindString("id");
        if (sheets.insert(id).second) {
          const std::string& from = *request->FindString("from");
          EXPECT_NE(from.find("/" + base::FilePath(shell).BaseName().value()), std::string::npos) << from;
          EXPECT_EQ(*request->FindString("spaceId"), work.value());
          EXPECT_TRUE(CluAgentSessions::Get().Decide(id, allow));
        }
      }
      base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
      return process.WaitForExitWithTimeout(base::TimeDelta(), &code);
    }));
    EXPECT_EQ(code, 0);
    std::string worked;
    EXPECT_TRUE(base::ReadFileToString(count, &worked));
    int ok = -1;
    EXPECT_TRUE(base::StringToInt(base::TrimWhitespaceASCII(worked, base::TRIM_ALL), &ok)) << worked;
    return std::make_pair(sheets.size(), ok);
  };
  auto rio_log = [&] {
    std::string text;
    base::ReadFileToString(log, &text);
    return text;
  };

  // One sheet, then all 20 calls work, and a new run of the same program asks nothing.
  EXPECT_EQ(run(agent(20), true), std::make_pair(size_t{1}, 20)) << rio_log();
  EXPECT_EQ(content::EvalJs(page, "document.title + ' ' + document.getElementById('q').value"), "clicked n17");
  EXPECT_EQ(run(agent(20), true), std::make_pair(size_t{0}, 20)) << rio_log();
  // Another program asks once. Refused, its 20 calls fail with that one sheet, and its next run asks once again.
  EXPECT_EQ(run({zsh.value(), loop.value(), "20"}, false), std::make_pair(size_t{1}, 0)) << rio_log();
  EXPECT_EQ(run({zsh.value(), loop.value(), "20"}, false), std::make_pair(size_t{1}, 0)) << rio_log();
  EXPECT_NE(rio_log().find("Work was not allowed"), std::string::npos) << rio_log();
  // The allowed program is still let in.
  EXPECT_EQ(run(agent(20), true), std::make_pair(size_t{0}, 20)) << rio_log();

  // Allowed from an interactive bash, every call it runs works; the next interactive bash asks again, and so does a
  // script file bash runs, which Don't Allow refuses.
  EXPECT_EQ(run({"/bin/bash", "--norc", "-i"}, true, typed), std::make_pair(size_t{1}, 3)) << rio_log();
  EXPECT_EQ(run({"/bin/bash", "--norc", "-i"}, true, typed), std::make_pair(size_t{1}, 3)) << rio_log();
  EXPECT_EQ(run({"/bin/bash", loop.value(), "3"}, false), std::make_pair(size_t{1}, 0)) << rio_log();
  // The agent's program is still let in.
  EXPECT_EQ(run(agent(3), true), std::make_pair(size_t{0}, 3)) << rio_log();

  // Stop on the held tab: the next run asks again, once.
  ASSERT_TRUE(CluAgentSessions::Get().Stop(tab));
  EXPECT_EQ(run(agent(20), true), std::make_pair(size_t{1}, 20)) << rio_log();

  // Deleting the space forgets the answer, for a run still going too: Rio has no other way to close a space.
  std::vector<std::string> still_going = agent(3);
  still_going.push_back(go.value());
  base::Process waiting = base::LaunchProcess(still_going, base::LaunchOptions());
  ASSERT_TRUE(waiting.IsValid());
  ASSERT_TRUE(base::test::RunUntil([&] { return base::PathExists(count); }));
  std::string session;
  {
    const base::DictValue state = CluAgentSessions::Get().StateValue();
    EXPECT_TRUE(state.Find("request")->is_none());
    const base::DictValue& newest = state.FindList("sessions")->front().GetDict();
    EXPECT_TRUE(newest.Find("endedAt")->is_none());
    session = *newest.FindString("id");
  }
  EXPECT_TRUE(CluAgentSessions::Get().Allowed(session, work.value()));
  base::test::TestFuture<base::expected<void, SpacesError>> deleted;
  space_actions::DeleteSpace(work.value(), deleted.GetCallback());
  ASSERT_TRUE(deleted.Get().has_value());
  EXPECT_FALSE(CluAgentSessions::Get().Allowed(session, work.value()));
  ASSERT_TRUE(base::WriteFile(go, ""));
  int code = -1;
  ASSERT_TRUE(base::test::RunUntil([&] {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    return waiting.WaitForExitWithTimeout(base::TimeDelta(), &code);
  }));
  EXPECT_EQ(code, 0);
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, SnapshotClicksAndFills) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/roadmap"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  EXPECT_NE(snapshot.Get().find(R"(e1 link \"Q4 roadmap\")"), std::string::npos) << snapshot.Get();
  EXPECT_NE(snapshot.Get().find(R"(e2 button \"New issue\")"), std::string::npos);
  content::TitleWatcher clicked(page, u"clicked");
  base::test::TestFuture<std::string> click;
  Call(Tool(2, "click", R"({"ref":"e2"})"), click);
  EXPECT_NE(click.Get().find("Done"), std::string::npos);
  // The click is a trusted input event: the page runs its handler after the answer.
  EXPECT_EQ(clicked.WaitAndGetTitle(), u"clicked");
  base::test::TestFuture<std::string> fill;
  Call(Tool(3, "fill", R"({"ref":"e3","text":"roadmap"})"), fill);
  EXPECT_NE(fill.Get().find("Done"), std::string::npos);
  EXPECT_EQ(content::EvalJs(page, "document.getElementById('q').value"), "roadmap");
  base::test::TestFuture<std::string> stale;
  Call(Tool(4, "click", R"({"ref":"e99"})"), stale);
  EXPECT_NE(stale.Get().find("new snapshot"), std::string::npos);
  base::test::TestFuture<std::string> junk;
  Call("not json", junk);
  EXPECT_NE(junk.Get().find("-32700"), std::string::npos);
  // Every action is in the session's log.
  const base::DictValue after = CluAgentSessions::Get().StateValue();
  const base::ListValue* sessions = after.FindList("sessions");
  ASSERT_EQ(sessions->size(), 1u);
  EXPECT_GE(sessions->front().GetDict().FindList("log")->size(), 4u);

  // Closing the held tab lets go of it. Another tab keeps the window open.
  const base::DictValue before = CluAgentSessions::Get().StateValue();
  ASSERT_TRUE(before.FindDict("holds")->contains(window().ActiveRowId()));
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/next"), std::nullopt, false).has_value());
  content::WebContentsDestroyedWatcher destroyed(page);
  page->ClosePage();
  destroyed.Wait();
  ASSERT_TRUE(base::test::RunUntil([] {
    const base::DictValue state = CluAgentSessions::Get().StateValue();
    return state.FindDict("holds")->empty();
  }));
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ReadGivesThePagesTextWithRefsToClick) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/accounts"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  base::test::TestFuture<std::string> read;
  Call(Tool(1, "read", "{}"), read);
  Decide(true);
  EXPECT_NE(read.Get().find("# Accounts"), std::string::npos) << read.Get();
  EXPECT_NE(read.Get().find("Name | Balance"), std::string::npos) << read.Get();
  EXPECT_NE(read.Get().find("[e1 link] Checking | $1,204.10"), std::string::npos) << read.Get();
  EXPECT_EQ(read.Get().find("private-draft"), std::string::npos) << read.Get();

  base::test::TestFuture<std::string> found;
  Call(Tool(2, "read", R"({"find":"checking"})"), found);
  EXPECT_NE(found.Get().find("$1,204.10"), std::string::npos) << found.Get();
  EXPECT_EQ(found.Get().find("# Accounts"), std::string::npos) << found.Get();

  // A ref from read clicks with no snapshot in between.
  content::TestNavigationObserver navigated(page);
  base::test::TestFuture<std::string> click;
  Call(Tool(3, "click", R"({"ref":"e1"})"), click);
  EXPECT_NE(click.Get().find("Done"), std::string::npos) << click.Get();
  navigated.Wait();
  EXPECT_EQ(page->GetLastCommittedURL().path(), "/next");

  // The text that offset pointed into is gone with the old page: no part of a fresh read is passed off as its next
  // part.
  base::test::TestFuture<std::string> later;
  Call(Tool(4, "read", R"({"offset":10})"), later);
  EXPECT_NE(later.Get().find("The page changed since that read"), std::string::npos) << later.Get();
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ReadAndScreenshotNeedTheSpaceAllowed) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/accounts"), std::nullopt, true).has_value());
  ASSERT_TRUE(content::WaitForLoadStop(browser()->GetActiveTabInterface()->GetContents()));
  base::test::TestFuture<std::string> read;
  Call(Tool(1, "read", "{}"), read);
  Decide(false);
  EXPECT_NE(read.Get().find("was not allowed"), std::string::npos) << read.Get();
  EXPECT_EQ(read.Get().find("Checking"), std::string::npos) << read.Get();
  // Don't Allow holds for the session, so the screenshot is refused with no second sheet.
  base::test::TestFuture<std::string> shot;
  Call(Tool(2, "screenshot", "{}"), shot);
  EXPECT_NE(shot.Get().find("was not allowed"), std::string::npos) << shot.Get();
  EXPECT_EQ(shot.Get().find("image/png"), std::string::npos);
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, BackgroundTabIsReadAndCapturedWithoutShowingIt) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/accounts"), std::nullopt, true).has_value());
  content::WebContents* background = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(background));
  const std::string tab = CluTabId::Get(background);
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/next"), std::nullopt, true).has_value());
  content::WebContents* front = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_NE(front, background);
  ASSERT_TRUE(content::WaitForLoadStop(front));
  ASSERT_TRUE(base::test::RunUntil([&] { return background->GetVisibility() == content::Visibility::HIDDEN; }));

  base::test::TestFuture<std::string> read;
  Call(Tool(1, "read", base::StrCat({R"({"tab":")", tab, R"("})"})), read);
  Decide(true);
  EXPECT_NE(read.Get().find("$1,204.10"), std::string::npos) << read.Get();

  base::test::TestFuture<std::string> shot;
  Call(Tool(2, "screenshot", base::StrCat({R"({"tab":")", tab, R"("})"})), shot);
  EXPECT_NE(shot.Get().find("image/png"), std::string::npos) << shot.Get().substr(0, 300);
  EXPECT_EQ(MiddleColor(shot.Get()), SkColorSetRGB(0x20, 0xa0, 0x60));

  // Nothing came to the front, the page still reads hidden, and the capture let go of it.
  EXPECT_EQ(browser()->GetActiveTabInterface()->GetContents(), front);
  EXPECT_EQ(background->GetVisibility(), content::Visibility::HIDDEN);
  EXPECT_EQ(content::EvalJs(background, "document.visibilityState"), "hidden");
  EXPECT_FALSE(background->IsBeingCaptured());
}

// The tab is in a minimized window and another window is in front: read and screenshot reach it, and the window
// stays minimized.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, TabInAHiddenWindowIsReadAndCapturedWithoutShowingIt) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/accounts"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  content::WaitForCopyableViewInWebContents(page);
  const std::string tab = CluTabId::Get(page);
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(base::test::RunUntil([&] { return CluWindowState::Get(second->GetUnownedUserDataHost()) != nullptr; }));
  browser()->GetWindow()->Minimize();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return browser()->GetWindow()->IsMinimized() && page->GetVisibility() == content::Visibility::HIDDEN;
  }));

  base::test::TestFuture<std::string> read;
  Call(Tool(1, "read", base::StrCat({R"({"tab":")", tab, R"("})"})), read);
  Decide(true);
  EXPECT_NE(read.Get().find("[e1 link] Checking | $1,204.10"), std::string::npos) << read.Get();

  base::test::TestFuture<std::string> shot;
  Call(Tool(2, "screenshot", base::StrCat({R"({"tab":")", tab, R"("})"})), shot);
  EXPECT_NE(shot.Get().find("image/png"), std::string::npos) << shot.Get().substr(0, 300);
  EXPECT_EQ(MiddleColor(shot.Get()), SkColorSetRGB(0x20, 0xa0, 0x60));

  EXPECT_TRUE(browser()->GetWindow()->IsMinimized());
  EXPECT_EQ(page->GetVisibility(), content::Visibility::HIDDEN);
  EXPECT_EQ(content::EvalJs(page, "document.visibilityState"), "hidden");
  EXPECT_FALSE(page->IsBeingCaptured());
}

// The hold under screenshot: a background tab paints while it is held, nothing about it shows, its last active time
// stays, and two holds of one tab each let go.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, HoldingABackgroundTabShowsNothingAndLetsGo) {
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/accounts"), std::nullopt, true).has_value());
  content::WebContents* background = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(background));
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/next"), std::nullopt, true).has_value());
  ASSERT_TRUE(base::test::RunUntil([&] { return background->GetVisibility() == content::Visibility::HIDDEN; }));
  const base::TimeTicks last_active = background->GetLastActiveTimeTicks();

  base::ScopedClosureRunner first = HoldAgentPagePainting(background);
  EXPECT_TRUE(background->IsBeingCaptured());
  EXPECT_FALSE(background->IsBeingVisiblyCaptured());
  EXPECT_EQ(background->GetVisibility(), content::Visibility::HIDDEN);
  EXPECT_EQ(background->GetLastActiveTimeTicks(), last_active);
  EXPECT_EQ(content::EvalJs(background, "document.visibilityState"), "hidden");

  base::ScopedClosureRunner second = HoldAgentPagePainting(background);
  first.RunAndReset();
  EXPECT_TRUE(background->IsBeingCaptured());
  second.RunAndReset();
  EXPECT_FALSE(background->IsBeingCaptured());
  EXPECT_EQ(background->GetVisibility(), content::Visibility::HIDDEN);
}

// A hold whose tab closes first lets go safely.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, AHoldOutlivesItsTab) {
  std::unique_ptr<content::WebContents> contents =
      content::WebContents::Create(content::WebContents::CreateParams(browser()->GetProfile()));
  base::ScopedClosureRunner hold = HoldAgentPagePainting(contents.get());
  EXPECT_TRUE(contents->IsBeingCaptured());
  contents.reset();
  hold.RunAndReset();
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, SignInPagePausesForAClick) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/login"), std::nullopt, true).has_value());
  ASSERT_TRUE(content::WaitForLoadStop(browser()->GetActiveTabInterface()->GetContents()));
  const std::string row = window().ActiveRowId();
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  ASSERT_TRUE(snapshot.Wait());
  base::test::TestFuture<std::string> fill;
  Call(Tool(2, "fill", R"({"ref":"e2","text":"hunter2"})"), fill);
  // The element is pinned in the page before the card shows.
  ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty(); }));
  EXPECT_FALSE(fill.IsReady());
  const base::DictValue paused = CluAgentSessions::Get().StateValue();
  EXPECT_EQ(*paused.FindDict("holds")->FindDict(row)->FindString("paused"), "sign-in");
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
  EXPECT_NE(fill.Get().find("Stopped by the user"), std::string::npos);
}

// Continue runs only the action its card named: while it waits, a snapshot and every other action on the tab are
// refused, and a Continue with another pause's id approves nothing.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ContinueRunsOnlyThePausedActionItShowed) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/login"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  const std::string row = window().ActiveRowId();
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  ASSERT_TRUE(snapshot.Wait());
  base::test::TestFuture<std::string> user;
  Call(Tool(2, "fill", R"({"ref":"e1","text":"ada"})"), user);
  ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty(); }));
  const std::string first = PauseId(row);
  // Another action and a new snapshot are refused; the card still shows the first.
  base::test::TestFuture<std::string> password;
  Call(Tool(3, "fill", R"({"ref":"e2","text":"hunter2"})"), password);
  EXPECT_NE(password.Get().find("waiting for the user"), std::string::npos);
  base::test::TestFuture<std::string> again;
  Call(Tool(4, "snapshot", "{}"), again);
  EXPECT_NE(again.Get().find("waiting for the user"), std::string::npos);
  EXPECT_EQ(PauseId(row), first);
  const base::DictValue state = CluAgentSessions::Get().StateValue();
  const std::string* target = state.FindStringByDottedPath(base::StrCat({"holds.", row, ".target"}));
  ASSERT_TRUE(target);
  EXPECT_NE(target->find("fill"), std::string::npos);
  EXPECT_NE(target->find("e1"), std::string::npos);
  EXPECT_EQ(target->find("ada"), std::string::npos);
  EXPECT_FALSE(CluAgentSessions::Get().Resume(row, "00000000-0000-4000-8000-000000000000", true));
  EXPECT_FALSE(user.IsReady());
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, first, true));
  EXPECT_NE(user.Get().find("Done"), std::string::npos);
  EXPECT_EQ(content::EvalJs(page, "document.querySelector('[name=user]').value"), "ada");
  EXPECT_EQ(content::EvalJs(page, "document.querySelector('[name=pw]').value"), "");
}

// The element is pinned when the pause shows: Continue clicks it even when the refs name other elements by then, and
// refuses when it left the page.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ContinueActsOnThePinnedElement) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/two"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  const std::string row = window().ActiveRowId();
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  ASSERT_NE(snapshot.Get().find(R"(e1 button \"Buy Now\")"), std::string::npos) << snapshot.Get();
  base::test::TestFuture<std::string> buy;
  Call(Tool(2, "click", R"({"ref":"e1"})"), buy);
  ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty(); }));
  // e1 now names the Other button in the agent's world, as a renumbered snapshot would.
  ASSERT_TRUE(content::ExecJs(page,
                              "const r = window.__rioAgentRefs; const a = r.get('e1'); r.set('e1', r.get('e2'));"
                              "r.set('e2', a);",
                              content::EXECUTE_SCRIPT_DEFAULT_OPTIONS, ISOLATED_WORLD_ID_CHROME_INTERNAL));
  content::TitleWatcher title(page, u"bought");
  title.AlsoWaitForTitle(u"other");
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), true));
  EXPECT_NE(buy.Get().find("Done"), std::string::npos);
  EXPECT_EQ(title.WaitAndGetTitle(), u"bought");

  // Paused again on the (pinned) Buy Now, which then leaves the page: Continue refuses and clicks nothing.
  ASSERT_TRUE(content::ExecJs(page, "document.title = 'Two'"));
  base::test::TestFuture<std::string> snapshot2;
  Call(Tool(3, "snapshot", "{}"), snapshot2);
  ASSERT_TRUE(snapshot2.Wait());
  base::test::TestFuture<std::string> gone;
  Call(Tool(4, "click", R"({"ref":"e1"})"), gone);
  ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty(); }));
  ASSERT_TRUE(content::ExecJs(page, "document.getElementById('buy').remove()"));
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), true));
  EXPECT_NE(gone.Get().find("gone from the page"), std::string::npos) << gone.Get();
  EXPECT_EQ(page->GetTitle(), u"Two");
}

// Stop between Continue and the input: the click never reaches the page.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, StopBeforeTheInputSendsNothing) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/two"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  const std::string row = window().ActiveRowId();
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  ASSERT_TRUE(snapshot.Wait());
  base::test::TestFuture<std::string> buy;
  Call(Tool(2, "click", R"({"ref":"e1"})"), buy);
  ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty(); }));
  // Continue posts the act script; Stop lands before its answer comes back.
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), true));
  EXPECT_TRUE(CluAgentSessions::Get().Stop(row));
  EXPECT_NE(buy.Get().find("Stopped by the user"), std::string::npos);
  EXPECT_EQ(page->GetTitle(), u"Two");
}

// Enter in a form's field submits it: it pauses where clicking that form's submit button would.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, EnterInAFieldPausesLikeItsSubmitButton) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/shop"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  const std::string row = window().ActiveRowId();
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  ASSERT_TRUE(snapshot.Wait());
  // Typing into the coupon field runs at once.
  base::test::TestFuture<std::string> type;
  Call(Tool(2, "press", R"({"ref":"e1","key":"x"})"), type);
  EXPECT_NE(type.Get().find("Done"), std::string::npos);
  // Enter posts to /order/place, as the Apply button would: a purchase.
  base::test::TestFuture<std::string> enter;
  Call(Tool(3, "press", R"({"ref":"e1","key":"Enter"})"), enter);
  // The element is pinned in the page before the card shows.
  ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty(); }));
  EXPECT_FALSE(enter.IsReady());
  const base::DictValue paused = CluAgentSessions::Get().StateValue();
  EXPECT_EQ(*paused.FindDict("holds")->FindDict(row)->FindString("paused"), "purchase");
  // The card names what Enter submits, not only the field.
  EXPECT_EQ(*paused.FindDict("holds")->FindDict(row)->FindString("target"),
            "press Enter in \"Coupon\" (e1), which submits \"Apply\" on " + std::string(page->GetLastCommittedURL().host()));
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
  EXPECT_NE(enter.Get().find("Stopped by the user"), std::string::npos);
  // Enter in the tip field is its Pay now button.
  base::test::TestFuture<std::string> pay;
  Call(Tool(4, "press", R"({"ref":"e3","key":"Enter"})"), pay);
  ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty(); }));
  EXPECT_FALSE(pay.IsReady());
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
  EXPECT_NE(pay.Get().find("Stopped by the user"), std::string::npos);
  EXPECT_EQ(page->GetLastCommittedURL().path(), "/shop");
}

// Each snapshot's token is unique across documents, and every primary main-frame navigation to another document, a
// back/forward cache restore included, drops the tab's facts: an action never runs on refs another document's snapshot
// checked.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ActionsNeverUseAnotherDocumentsSnapshot) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/two"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  auto token = [&] {
    return content::EvalJs(page, "String(window.__rioAgentGen)", content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                           ISOLATED_WORLD_ID_CHROME_INTERNAL)
        .ExtractString();
  };
  base::test::TestFuture<std::string> first;
  Call(Tool(1, "snapshot", "{}"), first);
  Decide(true);
  ASSERT_NE(first.Get().find(R"(e1 button \"Buy Now\")"), std::string::npos) << first.Get();
  const std::string two = token();
  ASSERT_TRUE(content::NavigateToURL(page, embedded_test_server()->GetURL("/roadmap")));
  // The navigation dropped /two's facts: no action until a new snapshot.
  base::test::TestFuture<std::string> before;
  Call(Tool(2, "click", R"({"ref":"e1"})"), before);
  EXPECT_NE(before.Get().find("Take a new snapshot"), std::string::npos) << before.Get();
  base::test::TestFuture<std::string> second;
  Call(Tool(3, "snapshot", "{}"), second);
  ASSERT_TRUE(second.Wait());
  EXPECT_NE(token(), two);
  // Back to /two, from the back/forward cache when it serves it, with its old refs and token.
  content::TestNavigationObserver back(page);
  page->GetController().GoBack();
  back.Wait();
  ASSERT_EQ(page->GetLastCommittedURL().path(), "/two");
  content::TitleWatcher title(page, u"bought");
  base::test::TestFuture<std::string> click;
  Call(Tool(4, "click", R"({"ref":"e1"})"), click);
  EXPECT_NE(click.Get().find("Take a new snapshot"), std::string::npos) << click.Get();
  EXPECT_TRUE(PauseId(window().ActiveRowId()).empty());
  EXPECT_EQ(page->GetTitle(), u"Two");
  // A same-document navigation (replaceState, as a search page does on each input) keeps the
  // document and its refs.
  base::test::TestFuture<std::string> third;
  Call(Tool(5, "snapshot", "{}"), third);
  ASSERT_TRUE(third.Wait());
  ASSERT_TRUE(content::ExecJs(page, "history.replaceState(null, '', '/two?q=usb')"));
  ASSERT_TRUE(base::test::RunUntil([&] { return page->GetLastCommittedURL().query() == "q=usb"; }));
  base::test::TestFuture<std::string> other;
  Call(Tool(6, "click", R"({"ref":"e2"})"), other);
  EXPECT_NE(other.Get().find("Done"), std::string::npos) << other.Get();
  EXPECT_TRUE(base::test::RunUntil([&] { return page->GetTitle() == u"other"; }));
}

// The pause is decided and named on the element as it is when it is pinned, and Continue acts only when it is still
// that: a page that slips a Place order button in, or relabels the paused button, gets a new card instead.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, PauseFollowsTheElementAsItIsNow) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/coupon"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  const std::string row = window().ActiveRowId();
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  ASSERT_TRUE(snapshot.Wait());
  // After the snapshot, the page puts Place order ahead of Apply coupon: Enter in the coupon field now places the
  // order. The snapshot's facts said Apply coupon (no pause); the live check pauses and the card says so.
  ASSERT_TRUE(content::ExecJs(page,
                              "const b = document.createElement('button'); b.textContent = 'Place order';"
                              "b.onclick = (e) => { e.preventDefault(); document.title = 'ordered'; };"
                              "f.insertBefore(b, apply);"));
  base::test::TestFuture<std::string> enter;
  Call(Tool(2, "press", R"({"ref":"e1","key":"Enter"})"), enter);
  ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty(); }));
  const base::DictValue paused = CluAgentSessions::Get().StateValue();
  EXPECT_EQ(*paused.FindDict("holds")->FindDict(row)->FindString("paused"), "purchase");
  EXPECT_EQ(*paused.FindDict("holds")->FindDict(row)->FindString("target"),
            "press Enter in \"Coupon\" (e1), which submits \"Place order\" on " + std::string(page->GetLastCommittedURL().host()));
  const std::string first = PauseId(row);
  // Before Continue, the page relabels the order button: Continue does nothing and a new card names the change.
  ASSERT_TRUE(content::ExecJs(page, "f.querySelector('button').textContent = 'Subscribe yearly';"));
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, first, true));
  ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty() && PauseId(row) != first; }));
  EXPECT_FALSE(enter.IsReady());
  EXPECT_EQ(*CluAgentSessions::Get().StateValue().FindDict("holds")->FindDict(row)->FindString("target"),
            "press Enter in \"Coupon\" (e1), which submits \"Subscribe yearly\" on " +
                std::string(page->GetLastCommittedURL().host()));
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
  EXPECT_NE(enter.Get().find("Stopped by the user"), std::string::npos);
  EXPECT_EQ(page->GetTitle(), u"Coupon");
  EXPECT_EQ(page->GetLastCommittedURL().path(), "/coupon");
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, BuyButtonOnANeutralUrlPauses) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/dp/B0"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  const std::string row = window().ActiveRowId();
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  ASSERT_NE(snapshot.Get().find("Buy Now"), std::string::npos);
  base::test::TestFuture<std::string> click;
  Call(Tool(2, "click", R"({"ref":"e1"})"), click);
  // The element is pinned in the page before the card shows.
  ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty(); }));
  EXPECT_FALSE(click.IsReady());
  const base::DictValue paused = CluAgentSessions::Get().StateValue();
  EXPECT_EQ(*paused.FindDict("holds")->FindDict(row)->FindString("paused"), "purchase");
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
  EXPECT_NE(click.Get().find("Stopped by the user"), std::string::npos);
  EXPECT_EQ(page->GetTitle(), u"Product");
}

// Enter on a <select> submits its form on Mac (SubmitImplicitly from the menu list), so it
// pauses as clicking that form's Buy now would, and Stop leaves the order unplaced.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, EnterOnASelectPausesLikeItsFormsBuyButton) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/product/42"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  const std::string row = window().ActiveRowId();
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  ASSERT_NE(snapshot.Get().find("Quantity"), std::string::npos);
  base::test::TestFuture<std::string> enter;
  Call(Tool(2, "press", R"({"ref":"e1","key":"Enter"})"), enter);
  ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty(); }));
  EXPECT_FALSE(enter.IsReady());
  const base::DictValue paused = CluAgentSessions::Get().StateValue();
  EXPECT_EQ(*paused.FindDict("holds")->FindDict(row)->FindString("paused"), "purchase");
  EXPECT_EQ(*paused.FindDict("holds")->FindDict(row)->FindString("target"),
            "press Enter in \"Quantity\" (e1), which submits \"Buy now\" on " + std::string(page->GetLastCommittedURL().host()));
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
  EXPECT_NE(enter.Get().find("Stopped by the user"), std::string::npos);
  EXPECT_EQ(page->GetTitle(), u"Product");
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ClickIsTrustedInputWithUserActivation) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/menu"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  // Blink drops input until the page has painted (kHasNotPainted): in a slow VM the click could come first, answer
  // Done and never reach the button.
  content::WaitForCopyableViewInWebContents(page);
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  ASSERT_TRUE(snapshot.Wait());
  content::TitleWatcher title(page, u"trusted");
  title.AlsoWaitForTitle(u"untrusted");
  base::test::TestFuture<std::string> click;
  Call(Tool(2, "click", R"({"ref":"e1"})"), click);
  EXPECT_NE(click.Get().find("Done"), std::string::npos);
  EXPECT_EQ(title.WaitAndGetTitle(), u"trusted");
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, PressSendsRealKeys) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/keys"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  ASSERT_TRUE(snapshot.Wait());
  // A character types into the field.
  base::test::TestFuture<std::string> type;
  Call(Tool(2, "press", R"({"ref":"e1","key":"x"})"), type);
  EXPECT_NE(type.Get().find("Done"), std::string::npos);
  ASSERT_TRUE(base::test::RunUntil([&] { return content::EvalJs(page, "a.value").ExtractString() == "x"; }));
  // Tab moves focus.
  base::test::TestFuture<std::string> tab;
  Call(Tool(3, "press", R"({"ref":"e1","key":"Tab"})"), tab);
  EXPECT_NE(tab.Get().find("Done"), std::string::npos);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return content::EvalJs(page, "document.activeElement.id").ExtractString() == "b"; }));
  // Enter in a textarea adds a newline and submits nothing.
  base::test::TestFuture<std::string> enter;
  Call(Tool(4, "press", R"({"ref":"e3","key":"Enter"})"), enter);
  EXPECT_NE(enter.Get().find("Done"), std::string::npos);
  ASSERT_TRUE(base::test::RunUntil([&] { return content::EvalJs(page, "t.value").ExtractString() == "\n"; }));
  EXPECT_EQ(page->GetLastCommittedURL().path(), "/keys");
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, TabsCutsTitlesOnCharacterBoundaries) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/cjk"), std::nullopt, true).has_value());
  ASSERT_TRUE(content::WaitForLoadStop(browser()->GetActiveTabInterface()->GetContents()));
  base::test::TestFuture<std::string> tabs;
  Call(Tool(1, "tabs", "{}"), tabs);
  Decide(true);
  // Without the boundary cut, base::Value's UTF-8 DCHECK fires before an answer comes back.
  EXPECT_NE(tabs.Get().find("\xE6\x97\xA5"), std::string::npos);
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, StateIsPerWindowAndNeverInPrivateWindows) {
  SetSwitch(true);
  Initialize();
  BrowserWindowInterface* second = CreateBrowser(browser()->GetProfile());
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  ASSERT_TRUE(CluWindowState::GetOrCreate(second) && CluWindowState::GetOrCreate(incognito));
  base::test::TestFuture<std::string> attach;
  Call(Tool(1, "attach", R"({"space":")" + window().space_id() + R"("})"), attach);
  ASSERT_FALSE(CluAgentSessions::Get().StateValue().Find("request")->is_none());
  // One request, one sheet: only one of the profile's windows asks.
  int asking = 0;
  for (BrowserWindowInterface* b : {static_cast<BrowserWindowInterface*>(browser()), second}) {
    if (!CluAgentController::StateFor(CluWindowState::GetOrCreate(b)).Find("request")->is_none()) {
      ++asking;
    }
  }
  EXPECT_EQ(asking, 1);
  Decide(true);
  ASSERT_TRUE(attach.Wait());
  // The private window sees no request, no hold and no session's log.
  const base::DictValue otr = CluAgentController::StateFor(CluWindowState::GetOrCreate(incognito));
  EXPECT_TRUE(otr.Find("request")->is_none());
  EXPECT_TRUE(otr.FindDict("holds")->empty());
  EXPECT_TRUE(otr.FindList("sessions")->empty());
  EXPECT_FALSE(CluAgentController::StateFor(&window()).FindList("sessions")->empty());
}

// Always allow from a verified app is saved in the profile in its first session, whose window opened before its first
// space existed (the row stayed in memory only, so the app asked again after a relaunch), and Remove takes
// it out of the profile too.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, AlwaysAllowIsSavedInTheProfile) {
  SetSwitch(true);
  ASSERT_TRUE(base::test::RunUntil([] { return CluAgentController::Get().listening(); }));
  base::Process sleep = base::LaunchProcess({"/bin/sleep", "60"}, base::LaunchOptions());
  ASSERT_TRUE(sleep.IsValid());
  // A verified app as ReadAgentPeer credits it (AgentAppMadeRequest is CluAgentRulesTest's).
  AgentPeer peer = AgentPeerForProcess(sleep.Pid());
  peer.app = AgentVerifiedApp{kAgentAppleTeam, "com.apple.Terminal", "Terminal"};
  CluAgentController::Get().ConnectionOpened(21, peer);
  InitializeCli(21, "Terminal");
  base::test::TestFuture<std::string> attach;
  CallOn(21, Tool(1, "attach", R"({"space":")" + window().space_id() + R"("})"), attach);
  ASSERT_TRUE(base::test::RunUntil([] { return !CluAgentSessions::Get().StateValue().Find("request")->is_none(); }));
  const base::DictValue state = CluAgentSessions::Get().StateValue();
  EXPECT_EQ(*state.FindStringByDottedPath("request.alwaysApp"), "Terminal");
  ASSERT_TRUE(CluAgentSessions::Get().Decide(*state.FindStringByDottedPath("request.id"), true, true));
  EXPECT_NE(attach.Get().find("Attached"), std::string::npos);

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  ASSERT_EQ(prefs->GetList(kAgentAlwaysAllowedPref).size(), 1u);
  const base::DictValue& row = prefs->GetList(kAgentAlwaysAllowedPref).front().GetDict();
  EXPECT_EQ(*row.FindString("bundleId"), "com.apple.Terminal");
  EXPECT_EQ(*row.FindString("teamId"), kAgentAppleTeam);
  EXPECT_EQ(*row.FindString("spaceId"), window().space_id());
  ASSERT_TRUE(CluAgentSessions::Get().RemoveAlways(kAgentAppleTeam, "com.apple.Terminal", window().space_id()));
  EXPECT_TRUE(prefs->GetList(kAgentAlwaysAllowedPref).empty());
  CluAgentController::Get().ConnectionClosed(21);
  sleep.Terminate(0, /*wait=*/true);
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, SwitchingOffClosesTheSocketAndEndsSessions) {
  SetSwitch(true);
  ASSERT_TRUE(base::test::RunUntil([] { return CluAgentController::Get().listening(); }));
  Initialize();
  base::test::TestFuture<std::string> attach;
  Call(Tool(1, "attach", R"({"space":")" + window().space_id() + R"("})"), attach);
  ASSERT_FALSE(CluAgentSessions::Get().StateValue().Find("request")->is_none());
  SetSwitch(false);
  EXPECT_FALSE(CluAgentController::Get().listening());
  EXPECT_NE(attach.Get().find("not allowed"), std::string::npos);
  EXPECT_TRUE(CluAgentSessions::Get().StateValue().Find("request")->is_none());
}

// Every tool that sends input waits for the user on a sign-in page, as click, fill and press do, and Stop sends nothing.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, EveryInputToolPausesOnASignInPage) {
  content::WebContents* page = Work("/login");
  const std::string row = window().ActiveRowId();
  base::ScopedAllowBlockingForTesting allow_blocking;
  const base::FilePath file = socket_dir_.GetPath().Append("cv.pdf");
  ASSERT_TRUE(base::WriteFile(file, "cv"));
  const std::pair<std::string, std::string> calls[] = {
      {"click", R"({"ref":"e3"})"},
      {"fill", R"({"ref":"e1","text":"ada"})"},
      {"type", R"({"ref":"e1","text":"ada"})"},
      {"press", R"({"ref":"e1","key":"x"})"},
      {"drag", R"({"ref":"e1","to":"e3"})"},
      {"upload", base::StrCat({R"({"ref":"e3","files":[")", file.value(), R"("]})"})},
  };
  for (const auto& [tool, args] : calls) {
    SCOPED_TRACE(tool);
    base::test::TestFuture<std::string> answer;
    Call(Tool(++last_id_, tool, args), answer);
    ASSERT_TRUE(base::test::RunUntil([&] { return answer.IsReady() || !PauseId(row).empty(); }));
    ASSERT_FALSE(answer.IsReady()) << answer.Get();
    EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
    EXPECT_NE(answer.Get().find("Stopped by the user"), std::string::npos);
  }
  EXPECT_EQ(content::EvalJs(page, "document.querySelector('[name=user]').value"), "");
  EXPECT_EQ(page->GetLastCommittedURL().path(), "/login");
}

// While the card waits, the page may be looked at as it stands, with `full` left out or false, and nothing else.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, APictureAsItStandsIsAllowedWhileACardWaits) {
  Work("/login");
  const std::string row = window().ActiveRowId();
  base::test::TestFuture<std::string> click;
  Call(Tool(++last_id_, "click", R"({"ref":"e3"})"), click);
  ASSERT_TRUE(base::test::RunUntil([&] { return click.IsReady() || !PauseId(row).empty(); }));
  ASSERT_FALSE(click.IsReady()) << click.Get();
  EXPECT_NE(Ask("screenshot", "{}").find("image/png"), std::string::npos);
  EXPECT_NE(Ask("screenshot", R"({"full":false})").find("image/png"), std::string::npos);
  EXPECT_NE(Ask("screenshot", R"({"full":true})").find("waiting for the user"), std::string::npos);
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
  EXPECT_NE(click.Get().find("Stopped by the user"), std::string::npos);
}

// A batch is no way around the card: its first input waits like any other, and what the user stopped ends it even with
// go_on.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ABatchChecksEachCallByItself) {
  content::WebContents* page = Work("/two");
  const std::string row = window().ActiveRowId();
  base::test::TestFuture<std::string> batch;
  Call(Tool(1, "batch", R"({"go_on":true,"calls":[{"tool":"click","arguments":{"ref":"e2"}},)"
                        R"({"tool":"click","arguments":{"ref":"e1"}},{"tool":"click","arguments":{"ref":"e2"}}]})"),
       batch);
  ASSERT_TRUE(base::test::RunUntil([&] { return batch.IsReady() || !PauseId(row).empty(); }));
  ASSERT_FALSE(batch.IsReady()) << batch.Get();
  EXPECT_EQ(page->GetTitle(), u"other");
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
  EXPECT_NE(batch.Get().find("Stopped by the user"), std::string::npos) << batch.Get();
  EXPECT_NE(batch.Get().find("1 calls did not run"), std::string::npos) << batch.Get();
  EXPECT_EQ(page->GetTitle(), u"other");
}

// A space whose own setting keeps agents out answers with no sheet.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ASpaceThatKeepsAgentsOutAsksNothing) {
  SetSwitch(true);
  Initialize();
  SpacePrivacyPatch patch;
  patch.allow_agents = false;
  ASSERT_TRUE(CluSpacesService::Get()->SetSpacePrivacy(window().space_id(), patch).has_value());
  EXPECT_NE(Ask("tabs", "{}").find("keeps agents out"), std::string::npos);
  EXPECT_TRUE(CluAgentSessions::Get().StateValue().Find("request")->is_none());
  // Closing it to agents while one is in stops the next call too.
  patch.allow_agents = true;
  ASSERT_TRUE(CluSpacesService::Get()->SetSpacePrivacy(window().space_id(), patch).has_value());
  base::test::TestFuture<std::string> tabs;
  Call(Tool(1, "tabs", "{}"), tabs);
  Decide(true);
  ASSERT_TRUE(tabs.Wait());
  patch.allow_agents = false;
  ASSERT_TRUE(CluSpacesService::Get()->SetSpacePrivacy(window().space_id(), patch).has_value());
  EXPECT_NE(Ask("tabs", "{}").find("keeps agents out"), std::string::npos);
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, GoesPlacesAndWaits) {
  content::WebContents* page = Work("/roadmap");
  const std::string next = embedded_test_server()->GetURL("/product/42").spec();
  EXPECT_NE(Ask("navigate", base::StrCat({R"({"url":")", next, R"("})"})).find("Product"), std::string::npos);
  EXPECT_NE(Ask("back", "{}").find("Roadmap"), std::string::npos);
  EXPECT_EQ(page->GetLastCommittedURL().path(), "/roadmap");
  EXPECT_NE(Ask("forward", "{}").find("Product"), std::string::npos);
  EXPECT_NE(Ask("reload", "{}").find("Loaded again"), std::string::npos);
  EXPECT_NE(Ask("wait", R"({"title":"product","text":"buy now","element":"select"})").find("Yes."), std::string::npos);
  EXPECT_NE(Ask("wait", R"({"text":"nowhere","timeout":1})").find("Not yet: text"), std::string::npos);
  EXPECT_NE(Ask("navigate", R"({"url":"file:///etc/passwd"})").find("only http and https"), std::string::npos);
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, HoversChoosesTypesAndAnswersADialog) {
  content::WebContents* page = Work("/tools");
  EXPECT_NE(Ask("select", R"({"ref":"e1","option":"Large"})").find("Done"), std::string::npos);
  EXPECT_EQ(content::EvalJs(page, "s.value"), "Large");
  EXPECT_NE(Ask("type", R"({"ref":"e2","text":"hello"})").find("Done"), std::string::npos);
  EXPECT_EQ(content::EvalJs(page, "ed.textContent"), "hello");
  EXPECT_NE(Ask("type", R"({"ref":"e2","text":"bye","clear":true})").find("Done"), std::string::npos);
  EXPECT_EQ(content::EvalJs(page, "ed.textContent"), "bye");
  // The page's dialog answers the click with what it says, and every page tool until it is answered.
  EXPECT_NE(Ask("click", R"({"ref":"e3"})").find("Delete the draft?"), std::string::npos);
  EXPECT_NE(Ask("snapshot", "{}").find("Delete the draft?"), std::string::npos);
  EXPECT_NE(Ask("dialog", R"({"accept":false})").find("Answered."), std::string::npos);
  EXPECT_EQ(page->GetTitle(), u"no");
  EXPECT_NE(Ask("hover", R"({"ref":"e6"})").find("Done"), std::string::npos);
  EXPECT_EQ(page->GetTitle(), u"over");
}

// What a page opens from an agent's click stays behind what the user looks at.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ATabThePageOpensStaysBehind) {
  content::WebContents* page = Work("/tools");
  EXPECT_NE(Ask("click", R"({"ref":"e4"})").find("opened a new tab behind"), std::string::npos);
  EXPECT_EQ(browser()->GetActiveTabInterface()->GetContents(), page);
}

// The answer names the new tab without its address's secrets, and a snapshot's link addresses have none either.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, AddressesInAnswersHideTheirSecrets) {
  Work("/tools");
  const std::string links = Ask("snapshot", R"({"urls":true,"role":"link"})");
  EXPECT_NE(links.find("/reset?token=[hidden]"), std::string::npos) << links;
  EXPECT_EQ(links.find("abc123secret"), std::string::npos) << links;
  const std::string opened = Ask("click", R"({"ref":"e7"})");
  EXPECT_NE(opened.find("/next?code=[hidden]"), std::string::npos) << opened;
  EXPECT_EQ(opened.find("abc123secret"), std::string::npos) << opened;
  EXPECT_EQ(Ask("tabs", "{}").find("abc123secret"), std::string::npos);
}

// It stays in the page's container too, as the user's own Cmd+click does.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ATabAnAgentOpensKeepsThePagesContainer) {
  CluModelService& model = *window().model();
  ASSERT_TRUE(base::test::RunUntil([&] { return model.loaded(); }));
  const std::string work = model.CreateContainer("Work", "blue");
  ASSERT_TRUE(model.SetSpaceContainer(window().space_id(), work));
  content::WebContents* page = Work("/roadmap");
  ASSERT_EQ(ContainerOfPage(page), work);
  // Without the default the new tab can only have it from the page.
  ASSERT_TRUE(model.SetSpaceContainer(window().space_id(), std::string()));
  const std::vector<std::string> before = model.tree().Today(window().space_id());
  EXPECT_NE(Ask("click", R"({"ref":"e1","modifiers":["meta"]})").find("Done"), std::string::npos);
  std::string opened;
  ASSERT_TRUE(base::test::RunUntil([&] {
    for (const std::string& id : model.tree().Today(window().space_id())) {
      if (!std::ranges::contains(before, id)) {
        opened = id;
      }
    }
    return !opened.empty() && window().FindTab(opened);
  }));
  EXPECT_EQ(model.tree().Get(opened)->container_id, work);
  EXPECT_EQ(ContainerOfPage(window().FindTab(opened)->GetContents()), work);
}

// The user allows an upload by the files' names, on any page; no picker shows.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, AnUploadWaitsForTheUserAndNamesItsFiles) {
  content::WebContents* page = Work("/tools");
  const std::string row = window().ActiveRowId();
  base::ScopedAllowBlockingForTesting allow_blocking;
  const base::FilePath file = socket_dir_.GetPath().Append("cv.pdf");
  ASSERT_TRUE(base::WriteFile(file, "cv"));
  base::test::TestFuture<std::string> upload;
  Call(Tool(1, "upload", base::StrCat({R"({"ref":"e5","files":[")", file.value(), R"("]})"})), upload);
  ASSERT_TRUE(base::test::RunUntil([&] { return upload.IsReady() || !PauseId(row).empty(); }));
  ASSERT_FALSE(upload.IsReady()) << upload.Get();
  const base::DictValue state = CluAgentSessions::Get().StateValue();
  EXPECT_EQ(*state.FindStringByDottedPath(base::StrCat({"holds.", row, ".paused"})), "upload");
  EXPECT_NE(state.FindStringByDottedPath(base::StrCat({"holds.", row, ".target"}))->find("cv.pdf"), std::string::npos);
  EXPECT_EQ(page->GetTitle(), u"Tools");
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), true));
  EXPECT_NE(upload.Get().find("Given."), std::string::npos) << upload.Get();
  EXPECT_EQ(page->GetTitle(), u"file cv.pdf");
}

// A file reaches the Mac only after the user's yes, whichever way the agent starts it.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ADownloadWaitsForTheUser) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  const base::FilePath folder = socket_dir_.GetPath().Append("saved");
  ASSERT_TRUE(base::CreateDirectory(folder));
  DownloadPrefs::FromBrowserContext(browser()->GetProfile())->SetDownloadPath(folder);
  Work("/files");
  const std::string row = window().ActiveRowId();
  auto target = [&] {
    const base::DictValue state = CluAgentSessions::Get().StateValue();
    const std::string* text = state.FindStringByDottedPath(base::StrCat({"holds.", row, ".target"}));
    return text ? *text : std::string();
  };
  const std::string tool =
      base::StrCat({R"({"url":")", embedded_test_server()->GetURL("/file").spec(), R"("})"});
  // The tool, the link, the link that opens a tab, and the file the page makes.
  for (int way = 0; way < 4; ++way) {
    SCOPED_TRACE(way);
    if (way) {
      EXPECT_NE(Ask("snapshot", "{}").find("Files"), std::string::npos);
    }
    auto start = [&](base::test::TestFuture<std::string>& answer) {
      Call(way == 0 ? Tool(++last_id_, "download", tool)
                    : Tool(++last_id_, "click", base::StrCat({R"({"ref":"e)", base::NumberToString(way), R"("})"})),
           answer);
      ASSERT_TRUE(base::test::RunUntil([&] { return !PauseId(row).empty(); }));
    };
    base::test::TestFuture<std::string> refused;
    start(refused);
    EXPECT_EQ(*CluAgentSessions::Get().StateValue().FindStringByDottedPath(base::StrCat({"holds.", row, ".paused"})),
              "download");
    EXPECT_NE(target().find(way == 3 ? "q3-export.txt" : "/file"), std::string::npos) << target();
    EXPECT_NE(target().find(" on 127.0.0.1"), std::string::npos) << target();
    if (way != 3) {
      EXPECT_TRUE(base::IsDirectoryEmpty(folder));
    }
    EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
    EXPECT_TRUE(refused.Wait());
    EXPECT_TRUE(base::test::RunUntil([&] { return base::IsDirectoryEmpty(folder); }));

    base::test::TestFuture<std::string> allowed;
    start(allowed);
    EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), true));
    EXPECT_TRUE(allowed.Wait());
    const base::FilePath file = folder.Append(way == 3 ? "q3-export.txt" : "q3-revenue.txt");
    std::string saved;
    EXPECT_TRUE(base::test::RunUntil([&] { return base::ReadFileToString(file, &saved) && !saved.empty(); }));
    EXPECT_EQ(saved, way == 3 ? "made here" : "the report");
    ASSERT_TRUE(base::DeleteFile(file));
  }
}

// Letting go of the tab before the file comes gets it past nobody either.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ADownloadNobodyAnswersForIsDropped) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  const base::FilePath folder = socket_dir_.GetPath().Append("saved");
  ASSERT_TRUE(base::CreateDirectory(folder));
  DownloadPrefs::FromBrowserContext(browser()->GetProfile())->SetDownloadPath(folder);
  content::WebContents* page = Work("/files");
  content::DownloadManager* manager = browser()->GetProfile()->GetDownloadManager();
  content::DownloadTestObserverTerminal ended(manager, 1, content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_FAIL);
  ASSERT_NE(Ask("hover", R"({"ref":"e1"})").find("Done"), std::string::npos);
  ASSERT_NE(Ask("detach", "{}").find("Detached"), std::string::npos);
  ASSERT_TRUE(content::ExecJs(page, "document.querySelector('a').click()"));
  ended.WaitForFinished();
  EXPECT_EQ(ended.NumDownloadsSeenInState(download::DownloadItem::CANCELLED), 1u);
  EXPECT_TRUE(base::IsDirectoryEmpty(folder));
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ConsoleAndRequestsHideSecrets) {
  Work("/tools");
  ASSERT_NE(Ask("reload", "{}").find("Loaded again"), std::string::npos);
  ASSERT_TRUE(base::test::RunUntil([&] { return Ask("network", "{}").find("/api") != std::string::npos; }));
  const std::string console = Ask("console", R"({"level":"error"})");
  EXPECT_NE(console.find("broken"), std::string::npos) << console;
  EXPECT_EQ(console.find("abc123secret"), std::string::npos) << console;
  EXPECT_EQ(Ask("network", "{}").find("abc123secret"), std::string::npos);
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, PicturesOfAWholePageAndOfOneElementAndAPdf) {
  Work("/accounts");
  EXPECT_NE(Ask("screenshot", R"({"full":true})").find("image/png"), std::string::npos);
  EXPECT_NE(Ask("screenshot", R"({"ref":"e1"})").find("image/png"), std::string::npos);
  EXPECT_NE(Ask("pdf", "{}").find("application/pdf"), std::string::npos);
  EXPECT_NE(Ask("styles", R"({"ref":"e1","names":["display"]})").find("display: inline"), std::string::npos);
}

// A page with no window works like a tab, is no tab, and becomes one when the user has to do something in it. It closes
// with its session.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, APageWithoutAWindowIsHandedOver) {
  Work("/roadmap");
  const std::string url = embedded_test_server()->GetURL("/accounts").spec();
  const std::string front = window().ActiveRowId();
  const std::string windowless = base::StrCat({R"({"windowless":true,"url":")", url, R"("})"});
  ASSERT_NE(Ask("open", windowless).find("Opened without a window"), std::string::npos);
  ASSERT_EQ(WindowlessAgentPages().size(), 1u);
  const std::string id = WindowlessAgentPages().front();
  EXPECT_NE(Ask("read", "{}").find("# Accounts"), std::string::npos);
  // The agent's own list says so, and the sidebar has no row for it.
  const std::string listed = Ask("tabs", "{}");
  ASSERT_NE(listed.find(id), std::string::npos) << listed;
  EXPECT_NE(listed.find("no window", listed.find(id)), std::string::npos) << listed;
  EXPECT_FALSE(window().model()->tree().Get(id));

  base::test::TestFuture<std::string> handoff;
  Call(Tool(1, "handoff", R"({"message":"Sign in"})"), handoff);
  ASSERT_TRUE(base::test::RunUntil([&] { return handoff.IsReady() || !PauseId(id).empty(); }));
  ASSERT_FALSE(handoff.IsReady()) << handoff.Get();
  EXPECT_TRUE(WindowlessAgentPages().empty());
  EXPECT_EQ(window().ActiveRowId(), front);
  // The page is the user's until they say so.
  EXPECT_NE(Ask("snapshot", base::StrCat({R"({"tab":")", id, R"("})"})).find("waiting for the user"), std::string::npos);
  EXPECT_TRUE(CluAgentSessions::Get().Resume(id, PauseId(id), true));
  EXPECT_NE(handoff.Get().find("says it is done"), std::string::npos);

  ASSERT_NE(Ask("open", windowless).find("Opened without a window"), std::string::npos);
  EXPECT_NE(Ask("detach", "{}").find("Detached"), std::string::npos);
  EXPECT_TRUE(base::test::RunUntil([] { return WindowlessAgentPages().empty(); }));
}

// An empty page is signed in nowhere, whatever the space's cookies say, keeps nothing for the next one, and never becomes
// a tab.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, AnEmptyPageHasNoneOfTheSpacesData) {
  content::WebContents* front = Work("/roadmap");
  ASSERT_TRUE(content::ExecJs(front, "document.cookie = 'who=ada; path=/'"));
  const std::string open = base::StrCat(
      {R"({"empty":true,"url":")", embedded_test_server()->GetURL("/accounts").spec(), R"("})"});
  for (int round = 0; round < 2; ++round) {
    ASSERT_NE(Ask("open", open).find("with no data"), std::string::npos);
    ASSERT_EQ(WindowlessAgentPages().size(), 1u);
    const std::string id = WindowlessAgentPages().front();
    EXPECT_TRUE(IsEmptyAgentPage(id));
    content::WebContents* page = FindAgentTab(&id)->contents;
    EXPECT_EQ(content::EvalJs(page, "document.cookie"), "") << round;
    ASSERT_TRUE(content::ExecJs(page, "document.cookie = 'who=agent; path=/'"));
    EXPECT_NE(Ask("handoff", R"({"message":"Sign in"})").find("can't be a tab"), std::string::npos);
    EXPECT_NE(Ask("close", "{}").find(R"("isError":false)"), std::string::npos);
    ASSERT_TRUE(WindowlessAgentPages().empty());
  }
  EXPECT_EQ(content::EvalJs(front, "document.cookie"), "who=ada");
}

// "Always open this site in this container" holds in an agent's page with no window too: it never goes there with the
// other container's sign-ins, and opening the address by itself takes the site's.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, APageWithoutAWindowKeepsTheContainerRules) {
  CluModelService& model = *window().model();
  ASSERT_TRUE(base::test::RunUntil([&] { return model.loaded(); }));
  const std::string bank = model.CreateContainer("Banking", "green");
  ASSERT_TRUE(model.SetContainerSite("bank.test", bank));
  Work("/roadmap");
  const std::string site = embedded_test_server()->GetURL("www.bank.test", "/accounts").spec();
  ASSERT_NE(Ask("open", base::StrCat({R"({"windowless":true,"url":")",
                                      embedded_test_server()->GetURL("/next").spec(), R"("})"}))
                .find("without a window"),
            std::string::npos);
  const std::string id = WindowlessAgentPages().front();
  const std::string refused = Ask("navigate", base::StrCat({R"({"url":")", site, R"("})"}));
  EXPECT_NE(refused.find("www.bank.test in a container of its own"), std::string::npos) << refused;
  EXPECT_NE(refused.find(R"("isError":true)"), std::string::npos) << refused;
  EXPECT_EQ(FindAgentTab(&id)->contents->GetLastCommittedURL().path(), "/next");

  ASSERT_NE(Ask("open", base::StrCat({R"({"windowless":true,"url":")", site, R"("})"})).find("without a window"),
            std::string::npos);
  for (const std::string& page : WindowlessAgentPages()) {
    if (page != id) {
      EXPECT_EQ(ContainerOfPage(FindAgentTab(&page)->contents), bank);
      EXPECT_EQ(FindAgentTab(&page)->contents->GetLastCommittedURL().spec(), site);
    }
  }
}

// Another size and scheme are the page's until reset or until the session lets go of the tab.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, APageTriesAnotherSizeAndScheme) {
  content::WebContents* page = Work("/roadmap");
  const int width = content::EvalJs(page, "innerWidth").ExtractInt();
  constexpr char kDark[] = "matchMedia('(prefers-color-scheme: dark)').matches";
  const bool dark = content::EvalJs(page, kDark).ExtractBool();
  const std::string scheme = dark ? "light" : "dark";
  EXPECT_NE(Ask("emulate", base::StrCat({R"({"width":390,"height":844,"scheme":")", scheme, R"("})"}))
                .find("390 by 844"),
            std::string::npos);
  EXPECT_EQ(content::EvalJs(page, "innerWidth"), 390);
  EXPECT_EQ(content::EvalJs(page, kDark), !dark);
  EXPECT_NE(Ask("screenshot", "{}").find("image/png"), std::string::npos);
  EXPECT_NE(Ask("emulate", R"({"reset":true})").find("As its tab again"), std::string::npos);
  EXPECT_EQ(content::EvalJs(page, "innerWidth"), width);
  EXPECT_EQ(content::EvalJs(page, kDark), dark);

  EXPECT_NE(Ask("emulate", R"({"width":500})").find("500 wide"), std::string::npos);
  EXPECT_EQ(content::EvalJs(page, "innerWidth"), 500);
  EXPECT_NE(Ask("detach", "{}").find("Detached"), std::string::npos);
  EXPECT_TRUE(base::test::RunUntil([&] { return content::EvalJs(page, "innerWidth") == width; }));
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, FindsArrangesAndClosesTabs) {
  Work("/roadmap");
  const std::string id = window().ActiveRowId();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("/next"), std::nullopt, false).has_value());
  const std::string tab = base::StrCat({R"("tab":")", id, R"(")"});
  EXPECT_NE(Ask("rename", base::StrCat({"{", tab, R"(,"name":"Plan"})"})).find("Plan"), std::string::npos);
  EXPECT_NE(Ask("find_tabs", R"({"query":"plan"})").find(id), std::string::npos);
  EXPECT_NE(Ask("folder", R"({"action":"create","name":"Trips"})").find("Trips"), std::string::npos);
  EXPECT_EQ(Ask("move", base::StrCat({"{", tab, R"(,"folder":"Trips"})"})).find(R"("isError":true)"), std::string::npos);
  EXPECT_NE(Ask("tabs", "{}").find("Trips"), std::string::npos);
  EXPECT_EQ(Ask("close", base::StrCat({"{", tab, "}"})).find(R"("isError":true)"), std::string::npos);
  // A tab in a folder is pinned: closed, its row stays and sleeps, as it does for the user.
  const std::string closed = Ask("find_tabs", R"({"query":"plan"})");
  EXPECT_NE(closed.find("asleep"), std::string::npos) << closed;
  EXPECT_FALSE(window().FindTab(id));
}

// A favorite is in every space, but its page belongs to the one it is open in: a session let into Work sees nothing of
// it while Private, which keeps agents out, shows it.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, FindTabsKeepsAFavoritesPageWithItsSpace) {
  content::WebContents* page = Work("/roadmap");
  const std::string work = window().space_id();
  const std::string favorite = window().ActiveRowId();
  ASSERT_TRUE(window().MoveRows({favorite}, DropTarget::Favorite(0), /*toast=*/false).has_value());
  ASSERT_TRUE(content::NavigateToURL(page, embedded_test_server()->GetURL("/accounts")));
  EXPECT_NE(Ask("find_tabs", R"({"query":"accounts"})").find(favorite), std::string::npos);
  const base::expected<std::string, SpacesError> closed =
      CluSpacesService::Get()->CreateSpace("Private", std::nullopt, std::nullopt, std::nullopt);
  ASSERT_TRUE(closed.has_value());
  SpacePrivacyPatch patch;
  patch.allow_agents = false;
  ASSERT_TRUE(CluSpacesService::Get()->SetSpacePrivacy(*closed, patch).has_value());
  ASSERT_TRUE(window().ShowSpace(*closed));
  ASSERT_EQ(FindAgentTab(&favorite)->space.id, *closed);
  EXPECT_EQ(Ask("find_tabs", R"({"query":"accounts"})").find(favorite), std::string::npos);
  EXPECT_EQ(Ask("tabs", base::StrCat({R"({"space":")", work, R"("})"})).find("/accounts"), std::string::npos);
  // What the user saved is every space's.
  EXPECT_NE(Ask("find_tabs", R"({"query":"roadmap"})").find("used in another space"), std::string::npos);
}

// History is a setting of its own and a question of its own.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, HistoryIsOffAndThenAskedForByItself) {
  Work("/roadmap");
  EXPECT_NE(Ask("history", "{}").find("Agents can't read history"), std::string::npos);
  CluAppSettings::Get()->SetGlobal(kBetaAgentHistoryKey, base::Value(true));
  base::test::TestFuture<std::string> history;
  Call(Tool(1, "history", R"({"query":"roadmap"})"), history);
  ASSERT_TRUE(base::test::RunUntil([] { return !CluAgentSessions::Get().StateValue().Find("request")->is_none(); }));
  EXPECT_FALSE(history.IsReady());
  EXPECT_EQ(*CluAgentSessions::Get().StateValue().FindStringByDottedPath("request.kind"), "history");
  Decide(true);
  EXPECT_NE(history.Get().find("Roadmap"), std::string::npos) << history.Get();
  // Visits belong to the profile, not to a space: another space of it that keeps agents out keeps the whole history,
  // whatever the user allowed before.
  const base::expected<std::string, SpacesError> closed =
      CluSpacesService::Get()->CreateSpace("Private", std::nullopt, std::nullopt, std::nullopt);
  ASSERT_TRUE(closed.has_value());
  SpacePrivacyPatch patch;
  patch.allow_agents = false;
  ASSERT_TRUE(CluSpacesService::Get()->SetSpacePrivacy(*closed, patch).has_value());
  ASSERT_TRUE(base::test::RunUntil([&] { return !AgentsMayReadHistoryOf(browser()->GetProfile()); }));
  EXPECT_NE(Ask("history", R"({"query":"roadmap"})").find("one history for all its spaces"), std::string::npos);
  EXPECT_NE(Ask("tabs", "{}").find("Roadmap"), std::string::npos);
  CluAppSettings::Get()->SetGlobal(kBetaAgentHistoryKey, base::Value(false));
  EXPECT_NE(Ask("history", "{}").find("Agents can't read history"), std::string::npos);
}

// A frame of the page's own site on another origin takes clicks and text by its own refs, and the page around it doesn't
// feel them.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ActsInAFrameOfTheSite) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("www.site.test", "/widgets"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  content::WaitForCopyableViewInWebContents(page);
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  EXPECT_NE(snapshot.Get().find("f1e1 text \\\"Search\\\""), std::string::npos) << snapshot.Get();
  EXPECT_NE(snapshot.Get().find("f1e2 button \\\"Press\\\""), std::string::npos) << snapshot.Get();

  content::TitleWatcher pressed(page, u"pressed");
  const std::string click = Ask("click", R"({"ref":"f1e2"})");
  EXPECT_EQ(click.find(R"("isError":true)"), std::string::npos) << click;
  EXPECT_EQ(pressed.WaitAndGetTitle(), u"pressed");
  content::TitleWatcher typed(page, u"typed maps");
  const std::string type = Ask("type", R"({"ref":"f1e1","text":"maps"})");
  EXPECT_EQ(type.find(R"("isError":true)"), std::string::npos) << type;
  EXPECT_EQ(typed.WaitAndGetTitle(), u"typed maps");

  content::TitleWatcher dropped(page, u"dropped");
  const std::string drag = Ask("drag", R"({"ref":"f1e3","to":"f1e4"})");
  EXPECT_EQ(drag.find(R"("isError":true)"), std::string::npos) << drag;
  EXPECT_EQ(dropped.WaitAndGetTitle(), u"dropped");
  EXPECT_NE(Ask("drag", R"({"ref":"f1e3","to":"e1"})").find("into or out of a frame"), std::string::npos);
  EXPECT_NE(Ask("screenshot", R"({"ref":"f1e4"})").find("image/png"), std::string::npos);

  // Something of the page's over the frame takes the click instead, so none is sent.
  ASSERT_TRUE(content::ExecJs(page, "const c = document.createElement('div'); c.style = 'position:fixed;inset:0;"
                                    "z-index:9'; c.onclick = () => { document.title = 'stolen'; };"
                                    "document.body.append(c);"));
  EXPECT_NE(Ask("click", R"({"ref":"f1e2"})").find("Something covers that ref"), std::string::npos);
  EXPECT_NE(Ask("drag", R"({"ref":"f1e2","dx":5})").find("Something covers that ref"), std::string::npos);
  EXPECT_NE(Ask("screenshot", R"({"ref":"f1e2"})").find("Something covers that ref"), std::string::npos);
  EXPECT_EQ(page->GetTitle(), u"dropped");
  // A frame that shows another document now has none of the old refs.
  ASSERT_TRUE(content::ExecJs(page, "document.querySelector('iframe').remove()"));
  EXPECT_NE(Ask("fill", R"({"ref":"f1e1","text":"a"})").find("That frame is gone"), std::string::npos);
}

// A frame of the page's own site on another origin is read, one from another site is only named, and the sign-in form in
// the first pauses a click on the page around it and one on its own button.
IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, AFrameOfTheSiteIsReadAndItsSignInPausesThePage) {
  SetSwitch(true);
  Initialize();
  ASSERT_TRUE(window().CreateRow(embedded_test_server()->GetURL("www.site.test", "/family"), std::nullopt, true).has_value());
  content::WebContents* page = browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::WaitForLoadStop(page));
  content::WaitForCopyableViewInWebContents(page);
  const std::string row = window().ActiveRowId();
  base::test::TestFuture<std::string> snapshot;
  Call(Tool(1, "snapshot", "{}"), snapshot);
  Decide(true);
  EXPECT_NE(snapshot.Get().find("e1 button \\\"Save\\\""), std::string::npos) << snapshot.Get();
  EXPECT_NE(snapshot.Get().find("In a frame from id.site.test"), std::string::npos) << snapshot.Get();
  EXPECT_NE(snapshot.Get().find("f1e3 button \\\"Sign in\\\""), std::string::npos) << snapshot.Get();
  EXPECT_EQ(snapshot.Get().find("Checking"), std::string::npos) << snapshot.Get();
  const std::string read = Ask("read", "{}");
  EXPECT_NE(read.find("[f1e3 button] Sign in"), std::string::npos) << read;
  EXPECT_NE(read.find("(frame from other.test, not read)"), std::string::npos) << read;
  EXPECT_EQ(read.find("$1,204.10"), std::string::npos) << read;

  base::test::TestFuture<std::string> click;
  Call(Tool(2, "click", R"({"ref":"e1"})"), click);
  ASSERT_TRUE(base::test::RunUntil([&] { return click.IsReady() || !PauseId(row).empty(); }));
  ASSERT_FALSE(click.IsReady()) << click.Get();
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
  EXPECT_NE(click.Get().find("Stopped by the user"), std::string::npos);
  EXPECT_EQ(page->GetTitle(), u"Family");

  base::test::TestFuture<std::string> sign_in;
  Call(Tool(3, "click", R"({"ref":"f1e3"})"), sign_in);
  ASSERT_TRUE(base::test::RunUntil([&] { return sign_in.IsReady() || !PauseId(row).empty(); }));
  ASSERT_FALSE(sign_in.IsReady()) << sign_in.Get();
  EXPECT_TRUE(CluAgentSessions::Get().Resume(row, PauseId(row), false));
  EXPECT_NE(sign_in.Get().find("Stopped by the user"), std::string::npos);
}

IN_PROC_BROWSER_TEST_F(CluAgentBrowserTest, ANoteIsReadOnTheNextVisit) {
  Work("/roadmap");
  EXPECT_NE(Ask("notes", R"({"text":"The list loads late."})").find("Noted for"), std::string::npos);
  EXPECT_NE(Ask("notes", "{}").find("The list loads late."), std::string::npos);
  EXPECT_NE(Ask("notes", R"({"text":""})").find("isError\":false"), std::string::npos);
  EXPECT_NE(Ask("notes", "{}").find("No note about"), std::string::npos);
}

}  // namespace
}  // namespace clu
