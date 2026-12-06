#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ts2::po {

// One message of a gettext PO file, the format translation editors such as Poedit open: a context
// that tells messages apart, the source text and its translation, with comments for the translator.
struct Message {
    std::vector<std::string> notes;       // "#." lines, shown to the translator
    std::vector<std::string> references;  // "#:" lines, where the text comes from
    std::string context;                  // msgctxt
    std::string source;                   // msgid
    std::string translation;              // msgstr, empty while untranslated
    bool fuzzy = false;                   // marked as needing review, so not used yet
};

// A PO file's text: a header naming UTF-8 and, when given, the language's code (such as "tr"), then
// the messages. A message without a source text is left out, as PO keeps that for the header.
std::string write(const std::vector<Message>& messages, std::string_view languageCode);

// The messages of a PO file, without its header and without messages kept as obsolete ("#~").
// Throws std::runtime_error naming the line for text that isn't PO: an unknown keyword, a string
// without its closing quote, a bad escape, a plural form, or a file over 256 MB.
std::vector<Message> read(std::string_view text);

} // namespace ts2::po
