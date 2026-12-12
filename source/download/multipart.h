#pragma once

#include <string>

// Multipart archive detection (Phase 9): recognizes split-file naming
// schemes so folder contents stay grouped and ordered part by part.
// Detection only — automatic joining of parts is NOT implemented
// (recorded as backlog in the plan); every part downloads as its own
// job in sequence.
namespace litch::download {

struct MultipartInfo {
    bool isPart = false;
    std::string groupKey;  // names sharing a key belong to one archive set
    int partIndex = 0;     // numeric part number as written in the name
};

// Recognizes:
//   - "<name>.part<N>.<ext>"   (e.g. game.part1.rar, game.part01.zip)
//   - "<name>.<NNN>"           (e.g. game.001, archive.000)
// groupKey drops the part marker but keeps the extension:
//   "game.part1.rar" -> "game.rar", "game.7z.001" -> "game.7z".
bool ParseMultipartName(const std::string& filename, MultipartInfo* out);

// Sort key ordering parts of one set together in part order. Parts sort
// by (groupKey, padded index); other names sort by their own file name.
std::string MultipartSortKey(const std::string& filename);

}  // namespace litch::download
