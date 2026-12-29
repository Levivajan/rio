// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MODEL_CLU_CONTAINERS_H_
#define CLU_BROWSER_MODEL_CLU_CONTAINERS_H_

#include <map>
#include <string>
#include <string_view>
#include <vector>

class GURL;

// The containers of one profile: named and colored sets of cookies and site data
// beside the profile's own, the sites that always open in one, and what each space's new tabs open in. Pure: the state
// and its rules. CluModelService owns and stores it, clu_container_partitions.h gives a page its storage.
namespace clu {

// MAX_CONTAINERS, MAX_CONTAINER_NAME and MAX_CONTAINER_SITES in src/shared/containers.ts.
inline constexpr size_t kMaxContainers = 32;
inline constexpr size_t kMaxContainerName = 60;
inline constexpr size_t kMaxContainerSites = 500;

struct Container {
  std::string id;
  std::string name;
  // One of kGroupColors.
  std::string color;

  friend bool operator==(const Container&, const Container&) = default;
};

struct ContainerSite {
  // Lower case, without "www."; the rule covers its subdomains too.
  std::string host;
  std::string container_id;

  friend bool operator==(const ContainerSite&, const ContainerSite&) = default;
};

class CluContainers {
 public:
  CluContainers();
  CluContainers(const CluContainers&);
  CluContainers& operator=(const CluContainers&);
  CluContainers(CluContainers&&);
  CluContainers& operator=(CluContainers&&);
  ~CluContainers();

  // The stored JSON (kContainersKey). Junk entries are skipped, and rules and defaults that name an unknown container
  // go; junk text is an empty state.
  static CluContainers FromJson(std::string_view json);
  std::string ToJson() const;

  const std::vector<Container>& list() const { return list_; }
  const std::vector<ContainerSite>& sites() const { return sites_; }
  // Removed containers whose data is still on disk: deleting it needs a launch in which nothing has loaded it.
  const std::vector<std::string>& removed() const { return removed_; }
  const Container* Find(std::string_view id) const;
  // `id` when such a container exists, else empty.
  std::string Known(std::string_view id) const;
  // What `space_id`'s new tabs open in, or empty.
  std::string SpaceDefault(std::string_view space_id) const;

  // Empty at the cap, or without a name. An unknown color is the first one no container uses.
  std::string Create(std::string_view name, std::string_view color);
  // `name`, or "`name` 2" and up while a container has it, so two never look the same. For an import, which must not
  // put another browser's cookies into a container it didn't make.
  std::string FreeName(std::string_view name) const;
  // An empty name or color keeps the old one.
  bool Update(std::string_view id, std::string_view name, std::string_view color);
  // The container, its rules and its defaults go; its id waits in removed() until ForgetRemoved().
  bool Remove(std::string_view id);
  void ForgetRemoved(std::string_view id);
  // `site` is what the user typed or a URL. An empty `container_id` forgets the rule. False for junk, an unknown
  // container or a full list.
  bool SetSite(std::string_view site, std::string_view container_id);
  bool SetSpaceDefault(std::string_view space_id, std::string_view container_id);
  // The defaults of spaces that are not in `space_ids` go. True when one did.
  bool KeepSpaces(const std::vector<std::string>& space_ids);

  // The most specific rule for a web URL, or null.
  const ContainerSite* RuleFor(const GURL& url) const;
  // Where a new tab at `url` opens that no other tab opened: the site's rule, else the space's default. A tab another
  // tab opened asks ForNavigation() with that tab's container and page.
  std::string ForNewTab(const GURL& url, std::string_view space_id) const;
  // Where a page goes that a tab in `current` opens, in itself or in a new tab, while it shows `from`. A rule acts on
  // entering its site from another one; inside the site the tab keeps the container it is in, so one the user chose
  // holds.
  std::string ForNavigation(const std::string& current,
                            const GURL& from,
                            const GURL& to) const;

 private:
  std::vector<Container> list_;
  std::vector<ContainerSite> sites_;
  std::map<std::string, std::string, std::less<>> spaces_;
  std::vector<std::string> removed_;
};

// Whether a page at `url` uses its tab's container: web pages, and the empty, blob and data documents they make. Rio's
// and Chromium's own pages and extension pages always use the profile's data.
bool UsesContainer(const GURL& url);

// containerHost() in src/shared/containers.ts: the host a typed site or a URL names, lower case without "www.", or
// empty.
std::string NormalizeContainerHost(std::string_view text);

}  // namespace clu

#endif  // CLU_BROWSER_MODEL_CLU_CONTAINERS_H_
