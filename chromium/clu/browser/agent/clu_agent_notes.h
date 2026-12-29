// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_NOTES_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_NOTES_H_

#include <string>
#include <string_view>

#include "base/time/time.h"
#include "base/values.h"
#include "url/gurl.h"

// What agents noted about sites, so the next one works them better: one short note per site, kept
// in the profile, read by any agent the user lets into it, and listed in Settings, where the user reads and deletes them.
// Pure, so clu_unittests covers it.
namespace clu {

// The profile pref: a dictionary of site to {text, at}.
inline constexpr char kAgentNotesPref[] = "clu.agent.notes";
inline constexpr size_t kAgentMaxNoteChars = 2000;
// The most sites with a note; the oldest goes when one more comes.
inline constexpr size_t kAgentMaxNotes = 100;

// The site a note is about: the host without "www.", empty for a page with none.
std::string AgentNoteSite(const GURL& url);
// Replaces the site's note, or deletes it for an empty text. What looks like a secret is hidden before it is kept. Returns
// what is wrong, empty when it was done.
std::string SetAgentNote(base::DictValue& notes, std::string_view site, std::string_view text, base::Time now);
// The note as an agent reads it, empty for none. An agent wrote it from a page, so it says it is data.
std::string AgentNoteText(const base::DictValue& notes, std::string_view site);
// {site, text, at} by site, for Settings.
base::ListValue AgentNoteRows(const base::DictValue& notes);

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_NOTES_H_
