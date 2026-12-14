#include <cstddef>
#include <cstdint>
#include <functional>
#include <unordered_set>

#include <gtest/gtest.h>

#include <caldera/resource_id.hpp>

namespace {
constexpr uint32_t max_index = 0x7FFFFFFF;

template <class TagTy>
[[nodiscard]] auto make_id(bool const transient, uint32_t const index) {
    auto id = caldera::BasicResourceID<TagTy>{};
    id.isTransient = transient;
    id.index = index;
    return id;
}

template <class TagTy>
[[nodiscard]] auto make_version(caldera::BasicResourceID<TagTy> const id, uint32_t const versionIdx) {
    auto version = caldera::BasicResourceVersion<TagTy>{id};
    version.versionIdx = versionIdx;
    return version;
}

using ResourceTags = ::testing::Types<caldera::ImageTag, caldera::BufferTag>;

template <class TagTy> struct BasicResourceID : ::testing::Test {};
template <class TagTy> struct BasicResourceVersion : ::testing::Test {};
} // namespace

TYPED_TEST_SUITE(BasicResourceID, ResourceTags);
TYPED_TEST_SUITE(BasicResourceVersion, ResourceTags);

TYPED_TEST(BasicResourceID, EqualIDsHaveEqualHashes) {
    using ID = caldera::BasicResourceID<TypeParam>;
    auto const hasher = std::hash<ID>{};

    auto const first = make_id<TypeParam>(true, 42);
    auto const second = make_id<TypeParam>(true, 42);

    EXPECT_EQ(hasher(first), hasher(second));
}

TYPED_TEST(BasicResourceID, IndexAffectsHash) {
    using ID = caldera::BasicResourceID<TypeParam>;
    auto const hasher = std::hash<ID>{};

    auto const first = make_id<TypeParam>(false, 1);
    auto const second = make_id<TypeParam>(false, 2);

    EXPECT_NE(hasher(first), hasher(second));
}

TYPED_TEST(BasicResourceID, TransientFlagAffectsHash) {
    using ID = caldera::BasicResourceID<TypeParam>;
    auto const hasher = std::hash<ID>{};

    auto const persistent = make_id<TypeParam>(false, 7);
    auto const transient = make_id<TypeParam>(true, 7);

    EXPECT_NE(hasher(persistent), hasher(transient));
}

TYPED_TEST(BasicResourceID, TransientFlagAndIndexDoNotOverlapInHash) {
    using ID = caldera::BasicResourceID<TypeParam>;
    auto const hasher = std::hash<ID>{};

    auto const flagOnly = make_id<TypeParam>(true, 0);
    auto const indexOnly = make_id<TypeParam>(false, max_index);

    EXPECT_NE(hasher(flagOnly), hasher(indexOnly));
}

TYPED_TEST(BasicResourceID, WorksAsUnorderedSetKey) {
    using ID = caldera::BasicResourceID<TypeParam>;
    auto ids = std::unordered_set<ID>{};
    auto const first = make_id<TypeParam>(false, 5);
    auto const second = make_id<TypeParam>(true, 5);
    auto const third = make_id<TypeParam>(false, 6);

    ids.insert(first);
    ids.insert(second);
    ids.insert(third);
    ids.insert(make_id<TypeParam>(false, 5));

    EXPECT_EQ(ids.size(), 3U);
    EXPECT_TRUE(ids.contains(first));
    EXPECT_TRUE(ids.contains(second));
    EXPECT_TRUE(ids.contains(third));
    EXPECT_FALSE(ids.contains(make_id<TypeParam>(true, 6)));
}

TYPED_TEST(BasicResourceID, EqualIDsCompareEqual) {
    auto const first = make_id<TypeParam>(true, 3);
    auto const second = make_id<TypeParam>(true, 3);

    EXPECT_TRUE(first == second);
    EXPECT_FALSE(first != second);
    EXPECT_FALSE(first < second);
    EXPECT_FALSE(first > second);
    EXPECT_TRUE(first <= second);
    EXPECT_TRUE(first >= second);
}

TYPED_TEST(BasicResourceID, DifferentIndicesCompareNotEqual) {
    auto const first = make_id<TypeParam>(false, 3);
    auto const second = make_id<TypeParam>(false, 4);

    EXPECT_TRUE(first != second);
    EXPECT_FALSE(first == second);
}

TYPED_TEST(BasicResourceID, DifferentTransientFlagsCompareNotEqual) {
    auto const persistent = make_id<TypeParam>(false, 3);
    auto const transient = make_id<TypeParam>(true, 3);

    EXPECT_TRUE(persistent != transient);
    EXPECT_FALSE(persistent == transient);
}

TYPED_TEST(BasicResourceID, OrdersByIndexWithinSameTransientFlag) {
    auto const smaller = make_id<TypeParam>(true, 3);
    auto const greater = make_id<TypeParam>(true, 4);

    EXPECT_TRUE(smaller < greater);
    EXPECT_TRUE(greater > smaller);
    EXPECT_TRUE(smaller <= greater);
    EXPECT_TRUE(greater >= smaller);
}

TYPED_TEST(BasicResourceID, OrdersByTransientFlagBeforeIndex) {
    auto const persistent = make_id<TypeParam>(false, max_index);
    auto const transient = make_id<TypeParam>(true, 0);

    EXPECT_TRUE(persistent < transient);
    EXPECT_TRUE(transient > persistent);
}

TYPED_TEST(BasicResourceVersion, InitFromIDGivesZeroVersionIndex) {
    auto const persistent = caldera::BasicResourceVersion<TypeParam>{make_id<TypeParam>(false, 9)};
    auto const transient = caldera::BasicResourceVersion<TypeParam>{make_id<TypeParam>(true, 9)};

    EXPECT_EQ(persistent.versionIdx, 0U);
    EXPECT_EQ(transient.versionIdx, 0U);
}

TYPED_TEST(BasicResourceVersion, InitFromIDKeepsID) {
    auto const id = make_id<TypeParam>(true, 9);

    auto const version = caldera::BasicResourceVersion<TypeParam>{id};

    EXPECT_TRUE(version.id == id);
}

TYPED_TEST(BasicResourceVersion, ConvertsImplicitlyFromID) {
    auto const id = make_id<TypeParam>(false, 9);

    caldera::BasicResourceVersion<TypeParam> const version = id;

    EXPECT_TRUE(version.id == id);
    EXPECT_EQ(version.versionIdx, 0U);
}

TYPED_TEST(BasicResourceVersion, EqualVersionsHaveEqualHashes) {
    using Version = caldera::BasicResourceVersion<TypeParam>;
    auto const hasher = std::hash<Version>{};

    auto const first = make_version(make_id<TypeParam>(true, 4), 2);
    auto const second = make_version(make_id<TypeParam>(true, 4), 2);

    EXPECT_EQ(hasher(first), hasher(second));
}

TYPED_TEST(BasicResourceVersion, VersionIndexAffectsHash) {
    using Version = caldera::BasicResourceVersion<TypeParam>;
    auto const hasher = std::hash<Version>{};
    auto const id = make_id<TypeParam>(true, 4);

    auto const first = make_version(id, 1);
    auto const second = make_version(id, 2);

    EXPECT_NE(hasher(first), hasher(second));
}

TYPED_TEST(BasicResourceVersion, IDAffectsHash) {
    using Version = caldera::BasicResourceVersion<TypeParam>;
    auto const hasher = std::hash<Version>{};

    auto const first = make_version(make_id<TypeParam>(true, 4), 1);
    auto const second = make_version(make_id<TypeParam>(true, 5), 1);

    EXPECT_NE(hasher(first), hasher(second));
}

TYPED_TEST(BasicResourceVersion, TransientFlagOfIDAffectsHash) {
    using Version = caldera::BasicResourceVersion<TypeParam>;
    auto const hasher = std::hash<Version>{};

    auto const persistent = make_version(make_id<TypeParam>(false, 4), 1);
    auto const transient = make_version(make_id<TypeParam>(true, 4), 1);

    EXPECT_NE(hasher(persistent), hasher(transient));
}

TYPED_TEST(BasicResourceVersion, WorksAsUnorderedSetKey) {
    using Version = caldera::BasicResourceVersion<TypeParam>;
    auto versions = std::unordered_set<Version>{};
    auto const id = make_id<TypeParam>(true, 4);
    auto const otherId = make_id<TypeParam>(true, 5);

    versions.insert(make_version(id, 0));
    versions.insert(make_version(id, 1));
    versions.insert(make_version(otherId, 0));
    versions.insert(make_version(id, 0));

    EXPECT_EQ(versions.size(), 3U);
    EXPECT_TRUE(versions.contains(make_version(id, 0)));
    EXPECT_TRUE(versions.contains(make_version(id, 1)));
    EXPECT_TRUE(versions.contains(make_version(otherId, 0)));
    EXPECT_FALSE(versions.contains(make_version(otherId, 1)));
}

TYPED_TEST(BasicResourceVersion, EqualVersionsCompareEqual) {
    auto const first = make_version(make_id<TypeParam>(true, 4), 2);
    auto const second = make_version(make_id<TypeParam>(true, 4), 2);

    EXPECT_TRUE(first == second);
    EXPECT_FALSE(first != second);
    EXPECT_FALSE(first < second);
    EXPECT_FALSE(first > second);
    EXPECT_TRUE(first <= second);
    EXPECT_TRUE(first >= second);
}

TYPED_TEST(BasicResourceVersion, DifferentVersionIndicesCompareNotEqual) {
    auto const id = make_id<TypeParam>(true, 4);

    auto const first = make_version(id, 1);
    auto const second = make_version(id, 2);

    EXPECT_TRUE(first != second);
    EXPECT_FALSE(first == second);
}

TYPED_TEST(BasicResourceVersion, DifferentIDsCompareNotEqual) {
    auto const first = make_version(make_id<TypeParam>(true, 4), 1);
    auto const second = make_version(make_id<TypeParam>(true, 5), 1);

    EXPECT_TRUE(first != second);
    EXPECT_FALSE(first == second);
}

TYPED_TEST(BasicResourceVersion, OrdersByVersionIndexForSameID) {
    auto const id = make_id<TypeParam>(true, 4);

    auto const smaller = make_version(id, 1);
    auto const greater = make_version(id, 2);

    EXPECT_TRUE(smaller < greater);
    EXPECT_TRUE(greater > smaller);
}

TYPED_TEST(BasicResourceVersion, OrdersByIDBeforeVersionIndex) {
    auto const smaller = make_version(make_id<TypeParam>(true, 4), 100);
    auto const greater = make_version(make_id<TypeParam>(true, 5), 0);

    EXPECT_TRUE(smaller < greater);
    EXPECT_TRUE(greater > smaller);
}