#pragma once

#include <I18n.h>
#include <OpdsClient.h>

#include <string>

#include "OpdsServerStore.h"

// Firmware-side OPDS steps shared by the catalog browser and the new-book check.
namespace opdssession {

// Point `client` at `server`, with its saved tokens and this device's language
// and EPUB variant preferences.
void begin(freeink::opds::OpdsClient& client, const OpdsServer& server);

// Save the client's current tokens for `server`, or clear them.
bool persistTokens(const freeink::opds::OpdsClient& client, const OpdsServer& server);

// Message for a failed OpdsClient::fetchFeed(). Read right after the fetch.
StrId failureMessage(freeink::opds::OpdsClient::FetchStatus status);

// Path a book is saved to, from the download folder and filename settings.
// Creates the folder, and falls back to the card's root when it cannot.
std::string downloadPath(const std::string& author, const std::string& title);

// `path`, or when that file exists the same name with a free number: "Emma (2).epub".
// Empty when every number tried is taken.
std::string unusedPath(const std::string& path);

// Check that a finished download is an EPUB, then register it with the library.
// Deletes the file and returns false when it is not one.
bool acceptEpub(const std::string& path);

}  // namespace opdssession
