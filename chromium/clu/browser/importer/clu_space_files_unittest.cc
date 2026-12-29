// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/importer/clu_space_files.h"

#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/strings/strcat.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "clu/browser/importer/clu_firefox_files.h"
#include "sql/database.h"
#include "sql/test/test_helpers.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace clu {
namespace {

// "folder(tab tab)" of a pinned tree in preorder, by title.
std::string Tree(const std::vector<ImportNode>& nodes) {
  std::string out;
  std::vector<std::string> open;
  for (const ImportNode& node : nodes) {
    while (!open.empty() && open.back() != node.parent_key) {
      out += ")";
      open.pop_back();
    }
    if (!out.empty() && !out.ends_with("(")) {
      out += " ";
    }
    out += node.title_override.value_or(node.title);
    if (node.folder) {
      out += "(";
      open.push_back(node.key);
    }
  }
  return out + std::string(open.size(), ')');
}

std::string Titles(const std::vector<ImportNode>& nodes) {
  std::string out;
  for (const ImportNode& node : nodes) {
    out += (out.empty() ? "" : " ") + node.title_override.value_or(node.title);
  }
  return out;
}

TEST(CluSpaceFilesTest, ZenBringsSpacesFoldersEssentialsAndOpenTabs) {
  const base::DictValue session = base::test::ParseJsonDict(R"({
    "spaces": [
      {"uuid": "b", "name": "Home", "icon": "chrome://browser/skin/zen-icons/selectable/star.svg", "position": 2},
      {"uuid": "a", "name": "Work", "icon": "💼", "position": 1,
       "theme": {"gradientColors": [{"c": [255, 0, 0]}, {"c": "#0000ff"}], "opacity": 0.5, "texture": 0.25}}],
    "folders": [
      {"id": "f1", "name": "Projects"},
      {"id": "f2", "name": "Rio", "parentId": "f1"},
      {"id": "s1", "name": "", "parentId": "f1", "splitViewGroup": true}],
    "tabs": [
      {"zenWorkspace": "a", "zenSyncId": "1", "pinned": true, "entries": [{"url": "https://a.example/", "title": "A"}]},
      {"zenWorkspace": "a", "zenSyncId": "2", "pinned": true, "groupId": "f2", "index": 1,
       "entries": [{"url": "https://b.example/", "title": "B"}, {"url": "https://later.example/", "title": "Later"}]},
      {"zenWorkspace": "a", "zenSyncId": "3", "pinned": true, "groupId": "s1", "zenStaticLabel": "Renamed",
       "_zenPinnedInitialState": {"entry": {"url": "https://c.example/", "title": "C"}},
       "entries": [{"url": "https://c.example/moved", "title": "Moved"}]},
      {"zenWorkspace": "a", "zenSyncId": "4", "zenEssential": true, "pinned": true,
       "entries": [{"url": "https://mail.example/", "title": "Mail"}]},
      {"zenWorkspace": "b", "zenSyncId": "5", "entries": [{"url": "https://d.example/", "title": "D"}]},
      {"zenWorkspace": "gone", "zenSyncId": "6", "entries": [{"url": "https://e.example/", "title": "E"}]},
      {"zenWorkspace": "a", "zenIsEmpty": true, "pinned": true, "groupId": "f1", "entries": []},
      {"zenWorkspace": "a", "entries": [{"url": "about:newtab", "title": "New Tab"}]},
      {"zenWorkspace": "a", "entries": [{"url": "moz-extension://x/", "title": "Reading helper"}]},
      7]})");
  const SidebarPlan plan = ParseZenSpaces(session, "zen/x");
  EXPECT_FALSE(plan.error);
  ASSERT_EQ(plan.spaces.size(), 2u);
  const SidebarSpacePlan& work = plan.spaces[0];
  EXPECT_EQ(work.key, "space:zen/x/a");
  EXPECT_EQ(work.name, "Work");
  EXPECT_EQ(work.emoji, "💼");
  ASSERT_TRUE(work.theme);
  EXPECT_EQ(work.theme->colors.size(), 2u);
  EXPECT_EQ(work.theme->intensity, 0.5);
  EXPECT_EQ(work.theme->grain, 0.25);
  EXPECT_EQ(Tree(work.pinned), "A Projects(Rio(B) Renamed)");
  EXPECT_EQ(work.pinned.back().url, "https://c.example/");
  EXPECT_EQ(Titles(work.today), "E");
  EXPECT_EQ(plan.spaces[1].name, "Home");
  EXPECT_FALSE(plan.spaces[1].emoji);
  EXPECT_EQ(Titles(plan.spaces[1].today), "D");
  ASSERT_EQ(plan.profiles.size(), 1u);
  EXPECT_EQ(Titles(plan.profiles[0].favorites), "Mail");
  EXPECT_EQ(plan.skipped.bad_urls, 1);
}

TEST(CluSpaceFilesTest, ZenBringsTheContainersInUse) {
  const base::ListValue identities = base::test::ParseJsonList(R"([
    {"userContextId": 1, "public": true, "color": "blue", "l10nId": "user-context-personal"},
    {"userContextId": 2, "public": true, "color": "turquoise", "l10nId": "user-context-work", "name": "Client"},
    {"userContextId": 3, "public": true, "color": "odd", "l10nId": "user-context-shopping"},
    {"userContextId": 4, "public": false, "name": "userContextIdInternal.thumbnail"},
    {"userContextId": 2, "public": true, "name": "Again"}, {"userContextId": -1, "public": true, "name": "x"}, 7])");
  const base::DictValue session = base::test::ParseJsonDict(R"({
    "spaces": [{"uuid": "a", "name": "A", "containerTabId": 2}, {"uuid": "b", "name": "B", "containerTabId": 4}],
    "tabs": [
      {"zenWorkspace": "a", "zenSyncId": "1", "userContextId": 0, "zenEssential": true, "pinned": true,
       "entries": [{"url": "https://mail.example/", "title": "Mail"}]},
      {"zenWorkspace": "a", "zenSyncId": "2", "userContextId": 2, "zenEssential": true, "pinned": true,
       "entries": [{"url": "https://mail.example/", "title": "Mail 2"}]},
      {"zenWorkspace": "a", "zenSyncId": "3", "userContextId": 3, "pinned": true,
       "entries": [{"url": "https://shop.example/", "title": "Shop"}]},
      {"zenWorkspace": "a", "zenSyncId": "4", "userContextId": 9, "entries": [{"url": "https://b.example/", "title": "B"}]}]})");
  const SidebarPlan plan = ParseZenSpaces(session, "z", ParseFirefoxContainers(identities));
  EXPECT_EQ(plan.containers, (std::vector<SidebarContainerPlan>{{.id = 2, .name = "Client", .color = "cyan"},
                                                                {.id = 3, .name = "Shopping", .color = ""}}));
  ASSERT_EQ(plan.spaces.size(), 2u);
  EXPECT_EQ(plan.spaces[0].source_container, 2);
  EXPECT_EQ(plan.spaces[1].source_container, 0);
  ASSERT_EQ(plan.profiles[0].favorites.size(), 2u);
  EXPECT_EQ(plan.profiles[0].favorites[0].source_container, 0);
  EXPECT_EQ(plan.profiles[0].favorites[1].source_container, 2);
  EXPECT_EQ(plan.spaces[0].pinned[0].source_container, 3);
  EXPECT_EQ(plan.spaces[0].today[0].source_container, 0);
}

TEST(CluSpaceFilesTest, JunkIsUnsupportedNotACrash) {
  EXPECT_TRUE(ParseZenSpaces(base::DictValue(), "z").error);
  EXPECT_TRUE(ParseZenSpaces(base::test::ParseJsonDict(R"({"spaces": [1, "x"]})"), "z").error);
  EXPECT_TRUE(ParseArdiaSpaces(base::DictValue(), "Default", "z").error);
  EXPECT_TRUE(ParseCrestSpaces(base::DictValue(), "Crest-1", "z").error);
  EXPECT_TRUE(ParseYabSpaces(base::ListValue(), {}, {}, "Default", "z").spaces.empty());
  // Folders that hold each other.
  const SidebarPlan loop = ParseZenSpaces(base::test::ParseJsonDict(R"({
    "spaces": [{"uuid": "a", "name": "A"}],
    "folders": [{"id": "x", "name": "X", "parentId": "y"}, {"id": "y", "name": "Y", "parentId": "x"}],
    "tabs": [{"zenWorkspace": "a", "groupId": "x", "entries": [{"url": "https://a.example/", "title": "T"}]}]})"), "z");
  ASSERT_EQ(loop.spaces.size(), 1u);
  EXPECT_EQ(Tree(loop.spaces[0].pinned), "Y(X(T))");
}

TEST(CluSpaceFilesTest, YabBringsTheSpacesThatSignInWithThePickedProfile) {
  const base::ListValue spaces = base::test::ParseJsonList(R"([
    {"id": "one", "name": "Personal", "icon": "🏠", "paint": {"swatch": "coral", "grainAmount": 0.5}},
    {"id": "two", "name": "Client", "ownSignIns": true}])");
  std::map<std::string, base::DictValue> sessions;
  sessions.emplace("ONE", base::test::ParseJsonDict(R"({"tabs": [
    {"kept": "true", "home": "https://a.example/", "homeTitle": "A", "url": "https://a.example/deep", "title": "Deep"},
    {"kept": true, "home": "https://b.example/", "homeTitle": "B", "folder": "f", "folderName": "Inner",
     "folderPath": [{"id": "o", "name": "Outer"}]},
    {"pin": "1", "home": "https://tile.example/", "homeTitle": "Tile"},
    {"url": "https://c.example/", "title": "C"}]})"));
  sessions.emplace("TWO", base::test::ParseJsonDict(R"({"tabs": [{"url": "https://d.example/", "title": "D"}]})"));
  sessions.emplace("00000000-0000-0000-0000-000000000A11", base::test::ParseJsonDict(R"({"tabs": [
    {"pin": "1", "home": "https://shared.example/", "homeTitle": "Shared"}, {"url": "https://x.example/"}]})"));
  const std::map<std::string, std::string> folders = {{"ONE", "Default"}, {"TWO", "space-TWO"}};
  const SidebarPlan first = ParseYabSpaces(spaces, sessions, folders, "Default", "y");
  ASSERT_EQ(first.spaces.size(), 1u);
  EXPECT_EQ(first.spaces[0].emoji, "🏠");
  ASSERT_TRUE(first.spaces[0].theme);
  EXPECT_EQ(first.spaces[0].theme->grain, 0.5);
  EXPECT_EQ(Tree(first.spaces[0].pinned), "A Outer(Inner(B))");
  EXPECT_EQ(first.spaces[0].pinned[0].url, "https://a.example/");
  EXPECT_EQ(Titles(first.spaces[0].today), "C");
  EXPECT_EQ(Titles(first.profiles[0].favorites), "Tile Shared");
  const SidebarPlan second = ParseYabSpaces(spaces, sessions, folders, "space-TWO", "y");
  ASSERT_EQ(second.spaces.size(), 1u);
  EXPECT_EQ(second.spaces[0].name, "Client");
  EXPECT_TRUE(second.profiles[0].favorites.empty());
}

TEST(CluSpaceFilesTest, ArdiaBringsAProfileAsASpaceWithEachPinOnce) {
  const base::DictValue session = base::test::ParseJsonDict(R"({
    "profileOrder": ["p2", "p1"],
    "profiles": {
      "p1": {"name": "Work", "icon": "🧰", "color": "green", "dataId": "default"},
      "p2": {"name": "Home", "dataId": "7",
             "theme": {"stops": [{"color": {"r": 1, "g": 0, "b": 0}}], "intensity": 0.4, "grain": 0.1}},
      "p3": {"name": "Parked", "dataId": "default"}},
    "focusedWindowId": {"rawValue": "w"}, "windowOrder": ["w2", "w1"],
    "windows": [{"id": "w1", "tabIds": ["1", "2", "3"]}, {"id": "w2", "tabIds": ["4", "5"]}],
    "groups": [{"id": "g", "name": "Docs", "pinned": true, "tabIds": ["2"]},
               {"id": "loose", "name": "Loose", "tabIds": ["3"]}],
    "tabs": [
      {"id": "1", "profileId": "p1", "pinKey": "k1", "pin": {"as": "tile"}, "pinnedUrl": "https://t.example/", "title": "T"},
      {"id": "2", "profileId": "p1", "pinKey": "k2", "pin": {"as": "row"}, "url": "https://a.example/", "title": "A"},
      {"id": "3", "profileId": "p1", "url": "https://b.example/", "title": "B"},
      {"id": "4", "profileId": "p1", "pinKey": "k2", "pin": {"as": "row"}, "url": "https://a.example/", "title": "A"},
      {"id": "5", "profileId": "p2", "url": "https://c.example/", "title": "C"}],
    "parkedPins": {"p3": {"tabs": [{"id": "9", "groupId": "pg", "pin": {"as": "row"}, "url": "https://p.example/", "title": "P"}],
                          "groups": [{"id": "pg", "name": "Aside"}]}}})");
  const SidebarPlan plan = ParseArdiaSpaces(session, "Default", "a");
  ASSERT_EQ(plan.spaces.size(), 2u);
  EXPECT_EQ(plan.spaces[0].name, "Work");
  EXPECT_TRUE(plan.spaces[0].theme);
  EXPECT_EQ(Titles(plan.spaces[0].today), "B");
  // The window in front (w2) has the pin outside a folder of its own; the pin comes once.
  size_t pins = 0;
  for (const ImportNode& node : plan.spaces[0].pinned) {
    pins += node.folder ? 0 : 1;
  }
  EXPECT_EQ(pins, 1u);
  EXPECT_EQ(plan.spaces[1].name, "Parked");
  EXPECT_EQ(Tree(plan.spaces[1].pinned), "Aside(P)");
  EXPECT_EQ(Titles(plan.profiles[0].favorites), "T");
  const SidebarPlan other = ParseArdiaSpaces(session, "Profile 7", "a");
  ASSERT_EQ(other.spaces.size(), 1u);
  EXPECT_EQ(other.spaces[0].theme->intensity, 0.4);
}

TEST(CluSpaceFilesTest, CrestBringsSavedRowsInTheirFolders) {
  const base::DictValue core = base::test::ParseJsonDict(R"({"spaces": [
    {"id": {"rawValue": "s1"}, "name": "Research", "symbol": "crest.emoji:🔬", "accent": "teal",
     "profile": {"id": "AB"},
     "folders": [{"id": "f", "title": "Papers"}],
     "tabs": [
       {"id": "1", "placement": "saved", "folderID": "f", "savedURL": "https://a.example/", "url": "https://a.example/2", "title": "A"},
       {"id": "2", "placement": "pinned", "savedURL": "https://tile.example/", "title": "Tile"},
       {"id": "3", "placement": "open", "url": "https://b.example/", "title": "B", "customTitle": "Mine"}],
     "archivedTabs": [
       {"tab": {"id": "4", "url": "https://old.example/", "title": "Old"}, "archivedAt": 700000000, "reason": "autoCleanup"},
       {"tab": {"id": "5", "url": "crest:start", "savedURL": "https://kept.example/", "title": "Kept"},
        "archivedAt": 700000060.5, "reason": "user"},
       {"tab": {"id": "6", "url": "https://never.example/"}, "archivedAt": 1e300}, {"archivedAt": 1}, 7]},
    {"id": "s2", "name": "Other", "profile": {"id": "CD"}}]})");
  const SidebarPlan plan = ParseCrestSpaces(core, "crest-ab", "c");
  ASSERT_EQ(plan.spaces.size(), 1u);
  EXPECT_EQ(plan.spaces[0].emoji, "🔬");
  EXPECT_TRUE(plan.spaces[0].theme);
  EXPECT_EQ(Tree(plan.spaces[0].pinned), "Papers(A)");
  EXPECT_EQ(Titles(plan.spaces[0].today), "Mine");
  EXPECT_EQ(Titles(plan.profiles[0].favorites), "Tile");

  ASSERT_EQ(plan.archive.size(), 2u);
  EXPECT_EQ(plan.archive[0].url, "https://old.example/");
  EXPECT_EQ(plan.archive[0].space_key, plan.spaces[0].key);
  EXPECT_EQ(plan.archive[0].archived_at, 1'678'307'200'000);
  EXPECT_TRUE(plan.archive[0].automatic);
  EXPECT_EQ(plan.archive[1].url, "https://kept.example/");
  EXPECT_FALSE(plan.archive[1].automatic);
  // The newest first, none older than Rio keeps, and no more than it holds.
  std::vector<SidebarArchiveItem> items = plan.archive;
  int skipped = 0;
  std::vector<ImportSkippedItem> named;
  LimitArchive(items, 1'678'307'300'000, 1'000'000, 1, skipped, named);
  ASSERT_EQ(items.size(), 1u);
  EXPECT_EQ(items[0].url, "https://kept.example/");
  EXPECT_EQ(skipped, 1);
  EXPECT_EQ(named.size(), 1u);
  LimitArchive(items, 1'700'000'000'000, 1'000'000, 5, skipped, named);
  EXPECT_TRUE(items.empty());
  EXPECT_EQ(skipped, 1);
}

TEST(CluSpaceFilesTest, PhiReadsTheStoreAndLeavesAgentsOut) {
  base::ScopedTempDir home;
  base::ScopedTempDir temp;
  ASSERT_TRUE(home.CreateUniqueTempDir());
  ASSERT_TRUE(temp.CreateUniqueTempDir());
  const ImportSource* phi = FindImportSource("phi");
  ASSERT_TRUE(phi);
  const base::FilePath data = ImportSourceDir(home.GetPath(), *phi);
  const base::FilePath profile = data.Append("Default");
  const base::FilePath folder = data.Append("Phi").Append("users").Append("u1").Append("localDB");
  ASSERT_TRUE(base::CreateDirectory(profile));
  ASSERT_TRUE(base::CreateDirectory(folder));
  EXPECT_FALSE(HasBrowserSpaces(home.GetPath(), *phi, profile));
  EXPECT_TRUE(ReadBrowserSpaces(home.GetPath(), *phi, profile, "p", temp.GetPath()).error);
  {
    sql::Database db(sql::test::kTestTag);
    ASSERT_TRUE(db.Open(folder.Append("LocalStore.sqlite")));
    ASSERT_TRUE(db.Execute(
        "CREATE TABLE ZTABDATAMODEL (Z_PK INTEGER PRIMARY KEY, ZTYPE INTEGER, ZURL TEXT, ZTITLE TEXT, "
        "ZOVERRIDETITLE TEXT, ZSECONDARYURL TEXT, ZSECONDARYTITLE TEXT, ZSPACEID TEXT, ZPROFILEID TEXT, "
        "ZISPINNEDTABDORMANT INTEGER, ZPARENT INTEGER, ZINDEX INTEGER)"));
    ASSERT_TRUE(db.Execute(
        "CREATE TABLE ZSPACEMODEL (Z_PK INTEGER PRIMARY KEY, ZSPACEID TEXT, ZNAME TEXT, ZICONNAME TEXT, "
        "ZCOLORHEX TEXT, ZPROFILEID TEXT, ZBOOKMARKROOT INTEGER, ZSORTORDER INTEGER)"));
    ASSERT_TRUE(db.Execute(
        "INSERT INTO ZSPACEMODEL VALUES (1, 's1', 'Home', 'emoji:1F3E0', '#FF0000', 'Default', NULL, 1),"
        "(2, 's2', 'R1', 'emoji:1F916', '#8E8E93', 'Default', NULL, 2),"
        "(3, 's3', 'Elsewhere', '', '', 'Profile 1', NULL, 3)"));
    ASSERT_TRUE(db.Execute(
        "INSERT INTO ZTABDATAMODEL VALUES (1, 3, NULL, 'root', NULL, NULL, NULL, 's1', NULL, 0, NULL, 0),"
        "(2, 3, NULL, 'Docs', NULL, NULL, NULL, NULL, NULL, 0, 1, 1),"
        "(3, 2, 'https://a.example/', 'A', 'Named', 'https://b.example/', 'B', NULL, NULL, 0, 2, 1),"
        "(4, 1, 'https://tile.example/', 'Tile', NULL, NULL, NULL, NULL, 'Default', 0, NULL, 1),"
        "(5, 1, 'https://old.example/', 'Old', NULL, NULL, NULL, NULL, 'Default', 1, NULL, 2)"));
  }
  EXPECT_TRUE(HasBrowserSpaces(home.GetPath(), *phi, profile));
  EXPECT_FALSE(SpacesHoldOpenTabs(*phi));
  const SidebarPlan plan = ReadBrowserSpaces(home.GetPath(), *phi, profile, "p", temp.GetPath());
  EXPECT_FALSE(plan.error);
  ASSERT_EQ(plan.spaces.size(), 1u);
  EXPECT_EQ(plan.spaces[0].emoji, "🏠");
  EXPECT_TRUE(plan.spaces[0].theme);
  EXPECT_EQ(Tree(plan.spaces[0].pinned), "Docs(Named B)");
  EXPECT_EQ(Titles(plan.profiles[0].favorites), "Tile");
  EXPECT_TRUE(base::IsDirectoryEmpty(temp.GetPath()));
}

}  // namespace
}  // namespace clu
