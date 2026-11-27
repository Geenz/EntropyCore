#include "BoxConst.h"
#include "fixture.h"
#include <memory>

int main()
{
    fixture_Archive* archive = fixture_Archive_new();
    fixture_Snapshot* snapshot = fixture_Archive_latest(archive);
    if (!archive || !snapshot || fixture_Snapshot_value(snapshot) != 42 ||
        fixture_Snapshot_revision_get(snapshot) != 0) return 1;
    fixture_Archive_delete(archive);
    if (fixture_Snapshot_value(snapshot) != 42) return 2;
    fixture_Snapshot_delete(snapshot);
    return 0;
}
