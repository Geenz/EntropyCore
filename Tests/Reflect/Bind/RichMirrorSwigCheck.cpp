#include "RichMirror.h"
#include "fixture.h"
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <utility>

namespace {

// Counts the heap blocks in use, so a copy the caller never freed shows as a difference.
size_t liveBlocks()
{
#if defined(_WIN32)
    _HEAPINFO info;
    info._pentry = nullptr;
    size_t blocks = 0;

    while (_heapwalk(&info) == _HEAPOK) {
        if (info._useflag == _USEDENTRY) {
            blocks++;
        }
    }

    return blocks;
#else
    return mallinfo2().uordblks;
#endif
}

}

int main()
{
    const size_t blocksBefore = liveBlocks();
    fixture_Ledger* ledger = fixture_Ledger_new();
    fixture_Entry* entry = fixture_Entry_new();
    fixture_Offset* offset = fixture_Offset_new();
    fixture_Label* label = fixture_Label_new();
    fixture_UnsignedCharVector* payload = fixture_UnsignedCharVector_new();
    fixture_UnsignedIntOptional rank = {1, 31};
    fixture_Entry_name_set(entry, "changed");
    fixture_Offset_x_set(offset, 4.5f);
    fixture_Entry_origin_set(entry, offset);
    fixture_Label_text_set(label, "nested");
    fixture_Label_size_set(label, 17);
    fixture_Entry_label_set(entry, label);
    fixture_UnsignedCharVector_push_back(payload, 7);
    fixture_Entry_payload_set(entry, payload);
    fixture_Entry_rank_set(entry, &rank);
    fixture_Ledger_store(ledger, entry);
    fixture_Entry* loaded = fixture_Ledger_load(ledger);
    const char* loadedName = fixture_Entry_name_get(loaded);
    fixture_Offset* loadedOrigin = fixture_Entry_origin_get(loaded);
    fixture_Label* loadedLabel = fixture_Entry_label_get(loaded);
    const char* loadedText = fixture_Label_text_get(loadedLabel);
    fixture_UnsignedIntOptional* loadedRank = fixture_Entry_rank_get(loaded);
    fixture_UnsignedCharVector* loadedPayload = fixture_Entry_payload_get(loaded);
    const bool valid = std::strcmp(loadedName, "changed") == 0 &&
        fixture_Offset_x_get(loadedOrigin) == 4.5f &&
        std::strcmp(loadedText, "nested") == 0 &&
        fixture_Label_size_get(loadedLabel) == 17 &&
        loadedRank->has &&
        loadedRank->value == 31 &&
        fixture_UnsignedCharVector_size(loadedPayload) == 1 &&
        fixture_UnsignedCharVector_get(loadedPayload, 0) == 7;
    fixture_UnsignedCharVector_delete(loadedPayload);
    std::free(loadedRank);
    std::free(const_cast<char*>(loadedText));
    fixture_Label_delete(loadedLabel);
    fixture_Offset_delete(loadedOrigin);
    std::free(const_cast<char*>(loadedName));
    fixture_Entry_delete(loaded);
    fixture_UnsignedCharVector_delete(payload);
    fixture_Label_delete(label);
    fixture_Offset_delete(offset);
    fixture_Entry_delete(entry);
    fixture_Ledger_delete(ledger);
    if (!valid) {
        return 1;
    }

    if (liveBlocks() != blocksBefore) {
        return 2;
    }

    return 0;
}
