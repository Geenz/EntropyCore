#include "BoxCast.h"
#include "fixture.h"
#include <memory>

int main()
{
    fixture_Leaf* leaf = fixture_createLeaf();
    if (!leaf || fixture_liveLeafCount() != 1 || fixture_Leaf_leafValue(leaf) != 41) return 1;
    auto* leafBox = reinterpret_cast<std::shared_ptr<fixture::Leaf>*>(leaf);
    fixture_Plain* plain = fixture_Leaf_asPlain(leaf);
    fixture_Shared* shared = fixture_Leaf_asShared(leaf);
    auto* plainBox = reinterpret_cast<std::shared_ptr<fixture::Plain>*>(plain);
    auto* sharedBox = reinterpret_cast<std::shared_ptr<fixture::Shared>*>(shared);
    if (!plain || !shared || plainBox->get() != static_cast<fixture::Plain*>(leafBox->get()) ||
        sharedBox->get() != static_cast<fixture::Shared*>(leafBox->get()) || leafBox->use_count() != 3 ||
        reinterpret_cast<const void*>(plainBox->get()) == reinterpret_cast<const void*>(leafBox->get()) ||
        reinterpret_cast<const void*>(sharedBox->get()) == reinterpret_cast<const void*>(leafBox->get()) ||
        fixture_Plain_plainValue(plain) != 17 || fixture_Shared_sharedValue(shared) != 23) return 2;
    fixture_Leaf_delete(leaf);
    if (fixture_liveLeafCount() != 1 || fixture_Shared_sharedValue(shared) != 23) return 3;
    fixture_Plain_delete(plain);
    fixture_Shared_delete(shared);
    if (fixture_liveLeafCount() != 0) return 4;

    fixture_ConstLeaf* constLeaf = fixture_createConstLeaf();
    fixture_ConstShared* constShared = fixture_ConstLeaf_asConstShared(constLeaf);
    auto* leafConstBox = reinterpret_cast<std::shared_ptr<const fixture::ConstLeaf>*>(constLeaf);
    auto* sharedConstBox = reinterpret_cast<std::shared_ptr<const fixture::ConstShared>*>(constShared);
    if (!constLeaf || !constShared || fixture_liveConstLeafCount() != 1 || leafConstBox->use_count() != 2 ||
        sharedConstBox->get() != static_cast<const fixture::ConstShared*>(leafConstBox->get()) ||
        fixture_ConstShared_constSharedValue(constShared) != 31) return 5;
    fixture_ConstLeaf_delete(constLeaf);
    if (fixture_liveConstLeafCount() != 1 || fixture_ConstShared_constSharedValue(constShared) != 31) return 6;
    fixture_ConstShared_delete(constShared);
    return fixture_liveConstLeafCount() == 0 ? 0 : 7;
}
