// Copyright 2026 The Rio Authors. All rights reserved.

// rio-translate: page translation on this Mac. Apple's Translation framework is Swift only,
// so the browser runs this small tool (Rio.app/Contents/Helpers/rio-translate). It opens no connection and downloads
// nothing: it translates only between languages macOS already has.
//
//   rio-translate languages              {"languages":["de","en",…]}
//   rio-translate status <from> <to>     {"status":"installed"}, "supported" (not on this Mac yet) or "unsupported"
//   rio-translate translate              reads {"from":"fr","to":"en","texts":[…]} on stdin, so no page text is ever in
//                                        a process's arguments; prints {"i":0,"t":"…"} as each text is done, in any
//                                        order, then {"done":true} or {"error":"not-installed"|"unsupported"|"failed"}
//
// Every answer is a line of JSON. Exit 0 with an answer, 64 for bad arguments or input. The browser ends it early by
// killing it; when the browser is gone, the next write ends it (SIGPIPE).

import Foundation
import Translation

let kMaxInput = 4 * 1024 * 1024
let kMaxTexts = 2000

func emit(_ value: [String: Any]) {
  guard var data = try? JSONSerialization.data(withJSONObject: value) else { return }
  data.append(0x0A)
  FileHandle.standardOutput.write(data)
}

func badUsage() -> Never {
  FileHandle.standardError.write(Data("usage: rio-translate languages | status <from> <to> | translate\n".utf8))
  exit(64)
}

// The bare code for a language with one entry ("ar-AE" is "ar"), as pages name it; both tags where there are two ("zh"
// and "zh-TW").
func languages() async -> [String] {
  let tags = await LanguageAvailability().supportedLanguages.map { $0.minimalIdentifier }
  let byCode = Dictionary(grouping: Set(tags)) { String($0.prefix { $0 != "-" }) }
  return byCode.flatMap { code, all in all.count == 1 ? [code] : Array(all) }.sorted()
}

func status(_ from: String, _ to: String) async -> String {
  switch await LanguageAvailability().status(
    from: Locale.Language(identifier: from), to: Locale.Language(identifier: to))
  {
  case .installed: return "installed"
  case .supported: return "supported"
  case .unsupported: return "unsupported"
  @unknown default: return "unsupported"
  }
}

func translate() async {
  guard let input = try? FileHandle.standardInput.read(upToCount: kMaxInput),
    let request = try? JSONSerialization.jsonObject(with: input) as? [String: Any],
    let from = request["from"] as? String, let to = request["to"] as? String,
    let texts = request["texts"] as? [String], !texts.isEmpty, texts.count <= kMaxTexts
  else { badUsage() }
  switch await status(from, to) {
  case "installed": break
  case "supported": return emit(["error": "not-installed"])
  default: return emit(["error": "unsupported"])
  }
  let session = TranslationSession(
    installedSource: Locale.Language(identifier: from), target: Locale.Language(identifier: to))
  let batch = texts.enumerated().map {
    TranslationSession.Request(sourceText: $0.element, clientIdentifier: String($0.offset))
  }
  do {
    for try await answer in session.translate(batch: batch) {
      guard let id = answer.clientIdentifier, let index = Int(id) else { continue }
      emit(["i": index, "t": answer.targetText])
    }
    emit(["done": true])
  } catch TranslationError.notInstalled {
    emit(["error": "not-installed"])
  } catch TranslationError.unsupportedLanguagePairing {
    emit(["error": "unsupported"])
  } catch {
    emit(["error": "failed"])
  }
}

@main
struct RioTranslate {
  static func main() async {
    let args = CommandLine.arguments
    switch args.count > 1 ? args[1] : "" {
    case "languages" where args.count == 2: emit(["languages": await languages()])
    case "status" where args.count == 4: emit(["status": await status(args[2], args[3])])
    case "translate" where args.count == 2: await translate()
    default: badUsage()
    }
  }
}
