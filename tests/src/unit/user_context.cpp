#include <cstddef>
#include <tuple>
#include <utility>

#include <gtest/gtest.h>

#include <caldera/caldera.hpp>

template <> class caldera::detail::TestAccess<caldera::UserContext> {
  public:
    using Specifics = std::tuple<ResourceMap &, ResourceStateManager &, CommandBufferDistributor &>;

    [[nodiscard]] static size_t regular_count(UserContext const &context) noexcept { return context.m_refs.size(); }

    [[nodiscard]] static Specifics specifics(UserContext &context) noexcept { return context.get_specifics(); }
};

namespace {
namespace detail = caldera::detail;

using caldera::CommandBufferDistributor;
using caldera::ResourceMap;
using caldera::ResourceStateManager;
using caldera::UserContext;

using Access = detail::TestAccess<UserContext>;

struct First {
    int value = 0;
};

struct Second {
    double value = 0.0;
};
} // namespace

TEST(UserContext, SpecificCheckIsFalseForEmptyContext) {
    auto const context = UserContext{};

    EXPECT_FALSE(context.has_specifics());
}

TEST(UserContext, SpecificCheckIsTrueWhenAllSpecificsAssigned) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};
    auto stateManager = ResourceStateManager{};
    auto distributor = CommandBufferDistributor{};

    context.assign<ResourceMap>(resourceMap);
    context.assign<ResourceStateManager>(stateManager);
    context.assign<CommandBufferDistributor>(distributor);

    EXPECT_TRUE(context.has_specifics());
}

TEST(UserContext, SpecificCheckIsFalseWithoutResourceMap) {
    auto context = UserContext{};
    auto stateManager = ResourceStateManager{};
    auto distributor = CommandBufferDistributor{};

    context.assign<ResourceStateManager>(stateManager);
    context.assign<CommandBufferDistributor>(distributor);

    EXPECT_FALSE(context.has_specifics());
}

TEST(UserContext, SpecificCheckIsFalseWithoutStateManager) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};
    auto distributor = CommandBufferDistributor{};

    context.assign<ResourceMap>(resourceMap);
    context.assign<CommandBufferDistributor>(distributor);

    EXPECT_FALSE(context.has_specifics());
}

TEST(UserContext, SpecificCheckIsFalseWithoutCommandBufferDistributor) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};
    auto stateManager = ResourceStateManager{};

    context.assign<ResourceMap>(resourceMap);
    context.assign<ResourceStateManager>(stateManager);

    EXPECT_FALSE(context.has_specifics());
}

TEST(UserContext, SpecificCheckIsNotSatisfiedByRegularTypes) {
    auto context = UserContext{};
    auto first = First{};
    auto second = Second{};

    context.assign<First>(first);
    context.assign<Second>(second);

    EXPECT_FALSE(context.has_specifics());
}

TEST(UserContext, SpecificCheckAsRegularReturnsNullptrForUnassignedSpecifics) {
    auto context = UserContext{};

    EXPECT_EQ(context.try_get<ResourceMap>(), nullptr);
    EXPECT_EQ(context.try_get<ResourceStateManager>(), nullptr);
    EXPECT_EQ(context.try_get<CommandBufferDistributor>(), nullptr);
}

TEST(UserContext, SpecificCheckAsRegularReturnsAddressesOfAssignedSpecifics) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};
    auto stateManager = ResourceStateManager{};
    auto distributor = CommandBufferDistributor{};

    context.assign<ResourceMap>(resourceMap);
    context.assign<ResourceStateManager>(stateManager);
    context.assign<CommandBufferDistributor>(distributor);

    EXPECT_EQ(context.try_get<ResourceMap>(), &resourceMap);
    EXPECT_EQ(context.try_get<ResourceStateManager>(), &stateManager);
    EXPECT_EQ(context.try_get<CommandBufferDistributor>(), &distributor);
}

TEST(UserContext, SpecificCheckAsRegularWorksOnConstContext) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};
    context.assign<ResourceMap>(resourceMap);

    auto const &constContext = std::as_const(context);

    EXPECT_EQ(constContext.try_get<ResourceMap>(), &resourceMap);
    EXPECT_EQ(constContext.try_get<ResourceStateManager>(), nullptr);
}

TEST(UserContext, SpecificCheckAsRegularDoesNotSeeOtherSpecifics) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};

    context.assign<ResourceMap>(resourceMap);

    EXPECT_EQ(context.try_get<ResourceStateManager>(), nullptr);
    EXPECT_EQ(context.try_get<CommandBufferDistributor>(), nullptr);
}

TEST(UserContext, SpecificStoringReturnsAssignedObjects) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};
    auto stateManager = ResourceStateManager{};
    auto distributor = CommandBufferDistributor{};

    context.assign<ResourceMap>(resourceMap);
    context.assign<ResourceStateManager>(stateManager);
    context.assign<CommandBufferDistributor>(distributor);

    EXPECT_EQ(&context.get<ResourceMap>(), &resourceMap);
    EXPECT_EQ(&context.get<ResourceStateManager>(), &stateManager);
    EXPECT_EQ(&context.get<CommandBufferDistributor>(), &distributor);
}

TEST(UserContext, SpecificStoringProvidesObjectsToExecutor) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};
    auto stateManager = ResourceStateManager{};
    auto distributor = CommandBufferDistributor{};
    context.assign<ResourceMap>(resourceMap);
    context.assign<ResourceStateManager>(stateManager);
    context.assign<CommandBufferDistributor>(distributor);

    auto const [mapRef, stateRef, distributorRef] = Access::specifics(context);

    EXPECT_EQ(&mapRef, &resourceMap);
    EXPECT_EQ(&stateRef, &stateManager);
    EXPECT_EQ(&distributorRef, &distributor);
}

TEST(UserContext, SpecificStoringReplacesPreviousObjectOnReassign) {
    auto context = UserContext{};
    auto firstMap = ResourceMap{};
    auto secondMap = ResourceMap{};

    context.assign<ResourceMap>(firstMap);
    context.assign<ResourceMap>(secondMap);

    EXPECT_EQ(context.try_get<ResourceMap>(), &secondMap);
}

TEST(UserContext, SpecificStoringDoesNotUseRegularStorage) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};
    auto stateManager = ResourceStateManager{};
    auto distributor = CommandBufferDistributor{};

    context.assign<ResourceMap>(resourceMap);
    context.assign<ResourceStateManager>(stateManager);
    context.assign<CommandBufferDistributor>(distributor);

    EXPECT_EQ(Access::regular_count(context), 0U);
}

TEST(UserContext, SpecificStoringDoesNotDisturbRegularObjects) {
    auto context = UserContext{};
    auto first = First{};
    auto resourceMap = ResourceMap{};
    context.assign<First>(first);

    context.assign<ResourceMap>(resourceMap);

    EXPECT_EQ(context.try_get<First>(), &first);
    EXPECT_EQ(Access::regular_count(context), 1U);
}

TEST(UserContext, RegularStoringReturnsAssignedObject) {
    auto context = UserContext{};
    auto first = First{};

    context.assign<First>(first);

    EXPECT_EQ(&context.get<First>(), &first);
}

TEST(UserContext, RegularStoringKeepsDifferentTypesIndependently) {
    auto context = UserContext{};
    auto first = First{};
    auto second = Second{};

    context.assign<First>(first);
    context.assign<Second>(second);

    EXPECT_EQ(&context.get<First>(), &first);
    EXPECT_EQ(&context.get<Second>(), &second);
    EXPECT_EQ(Access::regular_count(context), 2U);
}

TEST(UserContext, RegularStoringReplacesPreviousObjectOnReassign) {
    auto context = UserContext{};
    auto firstObject = First{};
    auto secondObject = First{};

    context.assign<First>(firstObject);
    context.assign<First>(secondObject);

    EXPECT_EQ(&context.get<First>(), &secondObject);
}

TEST(UserContext, RegularStoringDoesNotGrowOnReassign) {
    auto context = UserContext{};
    auto firstObject = First{};
    auto secondObject = First{};

    context.assign<First>(firstObject);
    context.assign<First>(secondObject);

    EXPECT_EQ(Access::regular_count(context), 1U);
}

TEST(UserContext, RegularStoringKeepsOtherTypesOnReassign) {
    auto context = UserContext{};
    auto first = First{};
    auto second = Second{};
    auto replacement = First{};
    context.assign<First>(first);
    context.assign<Second>(second);

    context.assign<First>(replacement);

    EXPECT_EQ(&context.get<First>(), &replacement);
    EXPECT_EQ(&context.get<Second>(), &second);
}

TEST(UserContext, RegularStoringDoesNotCopyObject) {
    auto context = UserContext{};
    auto first = First{.value = 1};
    context.assign<First>(first);

    context.get<First>().value = 5;
    EXPECT_EQ(first.value, 5);

    first.value = 9;
    EXPECT_EQ(context.get<First>().value, 9);
}

TEST(UserContext, RegularCheckReturnsNullptrForUnassignedType) {
    auto context = UserContext{};

    EXPECT_EQ(context.try_get<First>(), nullptr);
}

TEST(UserContext, RegularCheckReturnsAddressOfAssignedObject) {
    auto context = UserContext{};
    auto first = First{};
    context.assign<First>(first);

    EXPECT_EQ(context.try_get<First>(), &first);
}

TEST(UserContext, RegularCheckDoesNotMatchOtherTypes) {
    auto context = UserContext{};
    auto first = First{};
    context.assign<First>(first);

    EXPECT_EQ(context.try_get<Second>(), nullptr);
}

TEST(UserContext, RegularCheckWorksOnConstContext) {
    auto context = UserContext{};
    auto first = First{};
    context.assign<First>(first);

    auto const &constContext = std::as_const(context);

    EXPECT_EQ(constContext.try_get<First>(), &first);
    EXPECT_EQ(constContext.try_get<Second>(), nullptr);
}

TEST(UserContext, RegularCheckGetWorksOnConstContext) {
    auto context = UserContext{};
    auto first = First{};
    context.assign<First>(first);

    auto const &constContext = std::as_const(context);

    EXPECT_EQ(&constContext.get<First>(), &first);
}

#ifndef NDEBUG
TEST(UserContext, RegularCheckGetOfUnassignedTypeTerminates) {
    auto context = UserContext{};

    EXPECT_DEATH(std::ignore = context.get<First>(), "");
}

TEST(UserContext, RegularCheckGetOfUnassignedSpecificTerminates) {
    auto context = UserContext{};

    EXPECT_DEATH(std::ignore = context.get<ResourceMap>(), "");
}
#endif

TEST(UserContext, ConstVolatileIgnoredOnTryGet) {
    auto context = UserContext{};
    auto first = First{};
    context.assign<First>(first);

    EXPECT_EQ(context.try_get<First const>(), &first);
    EXPECT_TRUE(context.try_get<First volatile>() == &first);
    EXPECT_TRUE(context.try_get<First const volatile>() == &first);
}

TEST(UserContext, ConstVolatileIgnoredOnGet) {
    auto context = UserContext{};
    auto first = First{};
    context.assign<First>(first);

    EXPECT_EQ(&context.get<First const>(), &first);
    EXPECT_TRUE(&context.get<First volatile>() == &first);
    EXPECT_TRUE(&context.get<First const volatile>() == &first);
}

TEST(UserContext, ConstVolatileIgnoredOnAssign) {
    auto context = UserContext{};
    auto constObject = First{};
    auto volatileObject = Second{};

    context.assign<First const>(constObject);
    context.assign<Second volatile>(volatileObject);

    EXPECT_EQ(context.try_get<First>(), &constObject);
    EXPECT_EQ(context.try_get<Second>(), &volatileObject);
}

TEST(UserContext, ConstVolatileVariantsShareSingleEntry) {
    auto context = UserContext{};
    auto first = First{};
    auto second = First{};
    auto third = First{};
    auto fourth = First{};

    context.assign<First>(first);
    context.assign<First const>(second);
    context.assign<First volatile>(third);
    context.assign<First const volatile>(fourth);

    EXPECT_EQ(Access::regular_count(context), 1U);
    EXPECT_EQ(context.try_get<First>(), &fourth);
}

TEST(UserContext, ReferencesIgnoredOnAssign) {
    auto context = UserContext{};
    auto first = First{};
    auto second = Second{};

    context.assign<First &>(first);
    context.assign<Second const &>(second);

    EXPECT_EQ(context.try_get<First>(), &first);
    EXPECT_EQ(context.try_get<Second>(), &second);
    EXPECT_EQ(Access::regular_count(context), 2U);
}

TEST(UserContext, ConstVolatileIgnoredOnSpecificTryGet) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};
    auto stateManager = ResourceStateManager{};
    context.assign<ResourceMap>(resourceMap);
    context.assign<ResourceStateManager>(stateManager);

    EXPECT_EQ(context.try_get<ResourceMap const>(), &resourceMap);
    EXPECT_TRUE(context.try_get<ResourceMap volatile>() == &resourceMap);
    EXPECT_EQ(context.try_get<ResourceStateManager const>(), &stateManager);
}

TEST(UserContext, ConstVolatileIgnoredOnSpecificAssign) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};
    auto stateManager = ResourceStateManager{};
    auto distributor = CommandBufferDistributor{};

    context.assign<ResourceMap const>(resourceMap);
    context.assign<ResourceStateManager volatile>(stateManager);
    context.assign<CommandBufferDistributor const volatile>(distributor);

    EXPECT_TRUE(context.has_specifics());
    EXPECT_EQ(context.try_get<ResourceMap>(), &resourceMap);
    EXPECT_EQ(context.try_get<ResourceStateManager>(), &stateManager);
    EXPECT_EQ(context.try_get<CommandBufferDistributor>(), &distributor);
    EXPECT_EQ(Access::regular_count(context), 0U);
}

TEST(UserContext, ReferencesIgnoredOnSpecificAssign) {
    auto context = UserContext{};
    auto resourceMap = ResourceMap{};

    context.assign<ResourceMap &>(resourceMap);

    EXPECT_EQ(context.try_get<ResourceMap>(), &resourceMap);
}