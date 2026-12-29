// Copyright 2026 The Rio Authors. All rights reserved.

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/strcat.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu_test_util.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/ui/browser.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "clu/browser/reading/clu_reading_page.h"
#include "clu/browser/reading/clu_translator.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/site/clu_site_profile.h"
#include "clu/browser/site/clu_site_service.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_reading_handlers.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/models/menu_model.h"
#include "url/gurl.h"

// Reader and page translation in a real window: Chromium's distiller and language detection
// on real pages, the page script, the commands, the rules and the page context menu. A shell script answers for
// rio-translate, so nothing here depends on the Mac's languages or its macOS.
namespace clu {
namespace {

using CallFuture = base::test::TestFuture<mojom::CallResultPtr>;

constexpr char kEnglish[] = "/reading/article-en.html";
constexpr char kFrench[] = "/reading/article-fr.html";
constexpr char kNoArticle[] = "/reading/empty.html";

// Every text becomes "EN <index>"; indexes past the request's are junk to the browser.
constexpr char kTranslates[] =
    "case \"$1\" in\n"
    "  languages) echo '{\"languages\":[\"en\",\"fr\",\"de\"]}' ;;\n"
    "  status) echo '{\"status\":\"installed\"}' ;;\n"
    "  translate)\n"
    "    cat > /dev/null\n"
    "    i=0\n"
    "    while [ $i -lt 40 ]; do\n"
    "      echo \"{\\\"i\\\":$i,\\\"t\\\":\\\"EN $i\\\"}\"\n"
    "      i=$((i + 1))\n"
    "    done\n"
    "    echo '{\"done\":true}' ;;\n"
    "esac\n";
constexpr char kNotOnThisMac[] =
    "case \"$1\" in\n"
    "  languages) echo '{\"languages\":[\"en\",\"fr\",\"de\"]}' ;;\n"
    "  status) echo '{\"status\":\"supported\"}' ;;\n"
    "  *) exit 1 ;;\n"
    "esac\n";

class CluReadingBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    {
      base::ScopedAllowBlockingForTesting allow;
      ASSERT_TRUE(dir_.CreateUniqueTempDir());
    }
    UseHelper(kTranslates);
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->ServeFilesFromSourceDirectory("clu/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(CluShell::From(browser()));
    ASSERT_TRUE(base::test::RunUntil([&] { return window().model(); }));
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return GetCluSiteService(browser()->GetProfile())->loaded(); }));
    reader_ = std::make_unique<CluReaderHandler>(window().GetWeakPtr());
    translate_ = std::make_unique<CluTranslateHandler>(window().GetWeakPtr());
  }

  void TearDownOnMainThread() override {
    translate_.reset();
    reader_.reset();
    SetTranslatorHelperForTesting(base::FilePath());
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void UseHelper(const char* script) {
    base::ScopedAllowBlockingForTesting allow;
    const base::FilePath path = dir_.GetPath().AppendASCII("rio-translate");
    ASSERT_TRUE(base::WriteFile(path, base::StrCat({"#!/bin/sh\n", script})));
    ASSERT_TRUE(base::SetPosixFilePermissions(path, 0755));
    SetTranslatorHelperForTesting(path);
  }

  CluWindowState& window() { return *CluWindowState::GetOrCreate(browser()); }

  std::string Open(const std::string& path,
                   const std::string& host = "a.localhost") {
    base::expected<std::string, std::string> id =
        window().CreateRow(embedded_test_server()->GetURL(host, path),
                           std::nullopt, /*activate=*/true);
    EXPECT_TRUE(id.has_value());
    if (!id.has_value()) {
      return std::string();
    }
    EXPECT_TRUE(content::WaitForLoadStop(Contents(id.value())));
    return id.value();
  }

  content::WebContents* Contents(const std::string& row_id) {
    tabs::TabInterface* tab = window().FindTab(row_id);
    return tab ? tab->GetContents() : nullptr;
  }

  // tabs[row].reader or .translation as the window publishes it.
  base::DictValue Field(const std::string& row_id, const char* key) {
    const base::DictValue state = window().CurrentState();
    const base::DictValue* tab = state.FindDict("tabs")->FindDict(row_id);
    const base::DictValue* value = tab ? tab->FindDict(key) : nullptr;
    return value ? value->Clone() : base::DictValue();
  }
  bool ReaderIs(const std::string& row_id, const char* key, bool value) {
    return base::test::RunUntil([&] {
      return Field(row_id, "reader").FindBool(key) == value;
    });
  }
  std::string Text(const std::string& row_id, const char* key) {
    const base::DictValue translation = Field(row_id, "translation");
    const std::string* text = translation.FindString(key);
    return text ? *text : std::string();
  }
  bool StatusIs(const std::string& row_id, const std::string& status) {
    return base::test::RunUntil(
        [&] { return Text(row_id, "status") == status; });
  }

  // The page's side of Reader: its host element over an inert body.
  bool ReaderDrawn(const std::string& row_id) {
    return content::EvalJs(
               Contents(row_id),
               "document.body.inert && "
               "!!document.querySelector('[data-rio-reader]')")
        .ExtractBool();
  }
  bool NoReaderLeft(const std::string& row_id) {
    return content::EvalJs(
               Contents(row_id),
               "!document.body.inert && "
               "!document.querySelector('[data-rio-reader]')")
        .ExtractBool();
  }
  std::string Heading(const std::string& row_id) {
    return content::EvalJs(Contents(row_id),
                           "document.querySelector('h1').textContent")
        .ExtractString();
  }

  bool Command(const char* id, bool run = true) {
    return run ? window().RunCommand(id) : window().CanRunCommand(id);
  }

  // The names of the surfaces open over the window.
  bool SurfaceOpen(const std::string& name) {
    const base::DictValue state = window().CurrentState();
    const base::ListValue* surfaces =
        state.FindDict("windows")
            ->FindDict(window().window_id())
            ->FindListByDottedPath("overlay.surfaces");
    if (!surfaces) {
      return false;
    }
    for (const base::Value& surface : *surfaces) {
      const std::string* found = surface.GetDict().FindString("surface");
      if (found && *found == name) {
        return true;
      }
    }
    return false;
  }

  mojom::CallResultPtr Start(const std::string& row_id) {
    CallFuture done;
    translate_->Start(mojom::TranslateStartInput::New(
                          row_id, std::nullopt, std::nullopt),
                      done.GetCallback());
    return done.Take();
  }
  mojom::CallResultPtr ShowOriginal(const std::string& row_id) {
    CallFuture done;
    translate_->ShowOriginal(mojom::TranslateShowOriginalInput::New(row_id),
                             done.GetCallback());
    return done.Take();
  }

  // The menu a right-click on the page's background builds.
  std::unique_ptr<TestRenderViewContextMenu> PageMenu(
      const std::string& row_id) {
    content::ContextMenuParams params;
    params.page_url = params.frame_url = Contents(row_id)->GetLastCommittedURL();
    auto menu = std::make_unique<TestRenderViewContextMenu>(
        *Contents(row_id)->GetPrimaryMainFrame(), params);
    menu->Init();
    return menu;
  }
  static std::u16string LabelOf(TestRenderViewContextMenu& menu, int id) {
    const auto item = menu.GetMenuModelAndItemIndex(id);
    return item ? item->first->GetLabelAt(item->second) : std::u16string();
  }

  base::ScopedTempDir dir_;
  std::unique_ptr<CluReaderHandler> reader_;
  std::unique_ptr<CluTranslateHandler> translate_;
};

// A tab's own parts are destroyed in no fixed order. Chromium's translate driver may go before Rio's page.
IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluReadingPageLeavesATranslateDriverThatEndsFirst) {
  std::unique_ptr<content::WebContents> contents = content::WebContents::Create(
      content::WebContents::CreateParams(browser()->GetProfile()));
  ChromeTranslateClient::CreateForWebContents(contents.get());
  ASSERT_TRUE(CluReadingPage::GetOrCreate(contents.get()));
  contents->RemoveUserData(ChromeTranslateClient::UserDataKey());
  EXPECT_FALSE(ChromeTranslateClient::FromWebContents(contents.get()));
  EXPECT_TRUE(CluReadingPage::Get(contents.get()));
}

IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluReaderShowsAnArticleAndGivesThePageBack) {
  const std::string row = Open(kEnglish);
  EXPECT_TRUE(ReaderIs(row, "available", true));
  EXPECT_TRUE(NoReaderLeft(row));

  EXPECT_TRUE(Command("reader.toggle"));
  EXPECT_TRUE(ReaderIs(row, "on", true));
  EXPECT_TRUE(ReaderDrawn(row));

  EXPECT_TRUE(Command("reader.toggle"));
  EXPECT_TRUE(ReaderIs(row, "on", false));
  EXPECT_TRUE(base::test::RunUntil([&] { return NoReaderLeft(row); }));
  EXPECT_EQ(Heading(row), "A day at the harbour");
}

IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluReaderIsNotOfferedWithoutAnArticle) {
  const std::string row = Open(kNoArticle);
  EXPECT_TRUE(Command("reader.toggle"));
  // The page has the answer once the toast is up.
  EXPECT_TRUE(base::test::RunUntil([&] {
    const base::DictValue state = window().CurrentState();
    const base::ListValue* toasts = state.FindDict("windows")
                                        ->FindDict(window().window_id())
                                        ->FindList("toasts");
    return toasts && !toasts->empty();
  }));
  EXPECT_EQ(Field(row, "reader").FindBool("available"), false);
  EXPECT_EQ(Field(row, "reader").FindBool("on"), false);
  EXPECT_TRUE(NoReaderLeft(row));
}

IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluReaderEndsWithItsDocumentAndOpensItsPanel) {
  const std::string row = Open(kEnglish);
  ASSERT_TRUE(ReaderIs(row, "available", true));
  ASSERT_TRUE(Command("reader.toggle"));
  ASSERT_TRUE(ReaderIs(row, "on", true));
  EXPECT_TRUE(Command("reader.look"));
  EXPECT_TRUE(SurfaceOpen("reader-look"));

  ASSERT_TRUE(content::NavigateToURL(
      Contents(row), embedded_test_server()->GetURL("a.localhost", kNoArticle)));
  EXPECT_TRUE(ReaderIs(row, "on", false));
  EXPECT_TRUE(NoReaderLeft(row));
}

IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluTranslateOffersTranslatesAndShowsTheOriginal) {
  const std::string row = Open(kFrench);
  ASSERT_TRUE(StatusIs(row, "offer"));
  EXPECT_EQ(Text(row, "source"), "fr");
  EXPECT_EQ(Text(row, "target"), "en");
  EXPECT_FALSE(Command("translate.original", /*run=*/false));

  EXPECT_TRUE(Command("translate.page"));
  EXPECT_TRUE(SurfaceOpen("translate"));
  ASSERT_TRUE(Start(row)->is_value_json());
  ASSERT_TRUE(StatusIs(row, "translated"));
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return Heading(row).starts_with("EN "); }));

  EXPECT_TRUE(Command("translate.original"));
  EXPECT_TRUE(StatusIs(row, "offer"));
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return Heading(row) == "Une journée au port"; }));
}

// A frame of another site is a document of its own: translated after the page, also one that comes later, and back in its
// own words with the page. One in another language is left alone.
IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluTranslateGoesIntoFramesOfOtherSites) {
  const std::string row = Open(kFrench);
  ASSERT_TRUE(StatusIs(row, "offer"));
  const auto add = [&](const std::string& host, const std::string& path) {
    content::TestNavigationObserver loaded(Contents(row));
    EXPECT_TRUE(content::ExecJs(
        Contents(row),
        content::JsReplace("const f = document.createElement('iframe');"
                           "f.width = 600; f.height = 400; f.src = $1;"
                           "document.body.append(f);",
                           embedded_test_server()->GetURL(host, path))));
    loaded.Wait();
  };
  const auto heading = [&](size_t frame) {
    return content::EvalJs(
               content::ChildFrameAt(Contents(row)->GetPrimaryMainFrame(), frame),
               "document.querySelector('h1').textContent")
        .ExtractString();
  };
  add("b.localhost", kFrench);
  add("c.localhost", kEnglish);
  ASSERT_TRUE(Start(row)->is_value_json());
  ASSERT_TRUE(StatusIs(row, "translated"));
  EXPECT_TRUE(
      base::test::RunUntil([&] { return heading(0).starts_with("EN "); }));
  add("d.localhost", kFrench);
  EXPECT_TRUE(
      base::test::RunUntil([&] { return heading(2).starts_with("EN "); }));
  EXPECT_EQ(heading(1), "A day at the harbour");

  ASSERT_TRUE(ShowOriginal(row)->is_value_json());
  EXPECT_TRUE(base::test::RunUntil([&] {
    return heading(0) == "Une journée au port" &&
           heading(2) == "Une journée au port";
  }));
  EXPECT_EQ(Heading(row), "Une journée au port");
}

// A frame came while the tab was hidden, so the page's texts are counted anew when it shows: a job from before never
// writes into the new count.
IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluTranslateStopsTheOldJobWhenATabIsShownAgain) {
  // The first job answers after two seconds, with words of its own.
  UseHelper(
      "case \"$1\" in\n"
      "  languages) echo '{\"languages\":[\"en\",\"fr\",\"de\"]}' ;;\n"
      "  status) echo '{\"status\":\"installed\"}' ;;\n"
      "  translate)\n"
      "    cat > /dev/null\n"
      "    word=EN\n"
      "    if mkdir \"$0.first\" 2> /dev/null; then sleep 2; word=OLD; fi\n"
      "    i=0\n"
      "    while [ $i -lt 40 ]; do\n"
      "      echo \"{\\\"i\\\":$i,\\\"t\\\":\\\"$word $i\\\"}\"\n"
      "      i=$((i + 1))\n"
      "    done\n"
      "    echo '{\"done\":true}' ;;\n"
      "esac\n");
  const std::string row = Open(kFrench);
  ASSERT_TRUE(StatusIs(row, "offer"));
  ASSERT_TRUE(Start(row)->is_value_json());
  const base::FilePath first = dir_.GetPath().AppendASCII("rio-translate.first");
  ASSERT_TRUE(base::test::RunUntil([&] {
    base::ScopedAllowBlockingForTesting allow;
    return base::DirectoryExists(first);
  }));
  Contents(row)->WasHidden();
  {
    content::TestNavigationObserver loaded(Contents(row));
    ASSERT_TRUE(content::ExecJs(
        Contents(row),
        content::JsReplace("const f = document.createElement('iframe');"
                           "f.width = 600; f.height = 400; f.src = $1;"
                           "document.body.append(f);"
                           // The page is slow to count its texts: longer than the first job takes.
                           "document.addEventListener('visibilitychange', () => {"
                           "  const until = Date.now() + 3000;"
                           "  while (Date.now() < until) {}"
                           "});",
                           embedded_test_server()->GetURL("b.localhost", kFrench))));
    loaded.Wait();
  }
  Contents(row)->WasShown();
  ASSERT_TRUE(base::test::RunUntil([&] {
    return Heading(row).starts_with("EN ") || Heading(row).starts_with("OLD ");
  }));
  ASSERT_TRUE(StatusIs(row, "translated"));
  EXPECT_EQ(false, content::EvalJs(Contents(row),
                                   "document.body.innerText.includes('OLD ')"));
}

IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluTranslateLeavesPagesThePersonReadsAlone) {
  const std::string row = Open(kEnglish);
  EXPECT_TRUE(base::test::RunUntil([&] { return Text(row, "source") == "en"; }));
  EXPECT_EQ(Text(row, "status"), "none");
}

IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluTranslateSaysWhenTheLanguagesAreNotOnTheMac) {
  UseHelper(kNotOnThisMac);
  const std::string row = Open(kFrench);
  ASSERT_TRUE(StatusIs(row, "offer"));
  EXPECT_EQ(Text(row, "problem"), "not-installed");
  EXPECT_EQ(Heading(row), "Une journée au port");
}

// Never for this site holds for that site alone; turning it off offers again. Always for French starts by itself.
IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest, CluTranslateRulesAreKept) {
  const std::string row = Open(kFrench);
  ASSERT_TRUE(StatusIs(row, "offer"));
  auto set_rule = [&](const std::string& id, mojom::TranslateSetRuleInputRule rule,
                      bool on) {
    CallFuture done;
    translate_->SetRule(mojom::TranslateSetRuleInput::New(id, rule, on),
                        done.GetCallback());
    return done.Take()->is_value_json();
  };
  ASSERT_TRUE(set_rule(row, mojom::TranslateSetRuleInputRule::kNeverSite, true));
  EXPECT_TRUE(StatusIs(row, "none"));
  EXPECT_EQ(Field(row, "translation").FindBool("neverSite"), true);
  const std::string other = Open(kFrench, "b.localhost");
  EXPECT_TRUE(StatusIs(other, "offer"));

  ASSERT_TRUE(set_rule(row, mojom::TranslateSetRuleInputRule::kNeverSite, false));
  EXPECT_TRUE(StatusIs(row, "offer"));

  ASSERT_TRUE(set_rule(other, mojom::TranslateSetRuleInputRule::kAlwaysLanguage, true));
  EXPECT_TRUE(StatusIs(other, "translated"));
  const std::string third = Open(kFrench, "c.localhost");
  EXPECT_TRUE(StatusIs(third, "translated"));
  // The person put the original back: it stays.
  ASSERT_TRUE(ShowOriginal(third)->is_value_json());
  EXPECT_TRUE(StatusIs(third, "offer"));
}

IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluTranslateOffersNothingWithOffersOff) {
  const std::string row = Open(kFrench);
  ASSERT_TRUE(StatusIs(row, "offer"));
  CluAppSettings::Get()->SetGlobal(kTranslateOfferKey, base::Value(false));
  EXPECT_TRUE(StatusIs(row, "none"));
  // Asked for, it still translates.
  ASSERT_TRUE(Start(row)->is_value_json());
  EXPECT_TRUE(StatusIs(row, "translated"));
}

// A page made after the person chose the language reads it as it starts, not only when the setting changes.
IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluTranslateStartsWithTheChosenLanguage) {
  CluAppSettings::Get()->SetGlobal(kTranslateTargetKey, base::Value("de"));
  const std::string row = Open(kFrench);
  ASSERT_TRUE(StatusIs(row, "offer"));
  EXPECT_EQ(Text(row, "target"), "de");
}

IN_PROC_BROWSER_TEST_F(CluReadingBrowserTest,
                       CluReadingRowsOfThePageMenuActOnRiosOwn) {
  const std::string row = Open(kFrench);
  ASSERT_TRUE(StatusIs(row, "offer"));
  {
    std::unique_ptr<TestRenderViewContextMenu> menu = PageMenu(row);
    EXPECT_EQ(LabelOf(*menu, IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE),
              u"Show Reader");
    EXPECT_EQ(LabelOf(*menu, IDC_CONTENT_CONTEXT_TRANSLATE),
              u"Translate Page\u2026");
    EXPECT_FALSE(menu->IsItemPresent(IDC_CONTENT_CONTEXT_PARTIAL_TRANSLATE));
    menu->ExecuteCommand(IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE, 0);
  }
  EXPECT_TRUE(ReaderIs(row, "on", true));
  std::unique_ptr<TestRenderViewContextMenu> menu = PageMenu(row);
  EXPECT_EQ(LabelOf(*menu, IDC_CONTENT_CONTEXT_OPEN_IN_READING_MODE),
            u"Close Reader");
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_TRANSLATE, 0);
  EXPECT_TRUE(SurfaceOpen("translate"));
}

}  // namespace
}  // namespace clu
