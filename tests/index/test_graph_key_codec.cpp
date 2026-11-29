#include "index/detail/graph_key_codec.h"

#include <gtest/gtest.h>
#include <string>
#include <vector>

using namespace themis::index::detail;

TEST(GraphKeyCodecTest, SeparatesFamiliesAndAmbiguousLegacyComponents) {
    const auto a = graphKey(GraphKeyFamily::index, GraphKeyKind::out, {"a:b", "c"});
    const auto b = graphKey(GraphKeyFamily::index, GraphKeyKind::out, {"a", "b:c"});
    const auto c = graphKey(GraphKeyFamily::property, GraphKeyKind::out, {"a", "b", "c"});
    EXPECT_NE(a, b);
    EXPECT_NE(a, c);
    EXPECT_NE(b, c);
    EXPECT_NE(graphKey(GraphKeyFamily::index, GraphKeyKind::edge, {"a:b"}),
              graphKey(GraphKeyFamily::property, GraphKeyKind::edge, {"a", "b"}));
}

TEST(GraphKeyCodecTest, RoundTripsBinaryAndUsesComponentBoundedPrefixes) {
    const std::string binary{"a\0:b", 4};
    const auto key = graphKey(GraphKeyFamily::property, GraphKeyKind::out, {"g", binary, "edge"});
    const auto decoded = decodeGraphKey(key);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded->family, GraphKeyFamily::property);
    EXPECT_EQ(decoded->kind, GraphKeyKind::out);
    EXPECT_EQ(decoded->components, (std::vector<std::string>{"g", binary, "edge"}));
    EXPECT_TRUE(key.starts_with(graphKeyPrefix(GraphKeyFamily::property, GraphKeyKind::out, {"g", binary})));
    EXPECT_FALSE(key.starts_with(graphKeyPrefix(GraphKeyFamily::property, GraphKeyKind::out, {"g", "a"})));
    const auto empty = graphKey(GraphKeyFamily::index, GraphKeyKind::edge, {std::string_view{}});
    ASSERT_TRUE(decodeGraphKey(empty));
    EXPECT_EQ(decodeGraphKey(empty)->components, (std::vector<std::string>{""}));
}

TEST(GraphKeyCodecTest, RoundTripsEverySupportedFamilyAndKind) {
    struct Case {
        GraphKeyFamily family;
        GraphKeyKind kind;
        std::vector<std::string_view> components;
    };
    const std::string binary{"x\0:y", 4};
    const std::vector<Case> cases = {
        {GraphKeyFamily::index, GraphKeyKind::node, {binary}},
        {GraphKeyFamily::index, GraphKeyKind::edge, {binary}},
        {GraphKeyFamily::index, GraphKeyKind::out, {"g:a", binary}},
        {GraphKeyFamily::index, GraphKeyKind::in, {"g:a", binary}},
        {GraphKeyFamily::property, GraphKeyKind::node, {"g:a", binary}},
        {GraphKeyFamily::property, GraphKeyKind::edge, {"g:a", binary}},
        {GraphKeyFamily::property, GraphKeyKind::out, {"g:a", "", binary}},
        {GraphKeyFamily::property, GraphKeyKind::in, {"g:a", "", binary}},
        {GraphKeyFamily::property, GraphKeyKind::label, {"g:a", "", binary}},
        {GraphKeyFamily::property, GraphKeyKind::type, {"g:a", "", binary}},
    };
    std::vector<std::string> keys;
    for (const auto& test : cases) {
        auto key = graphKey(test.family, test.kind, test.components);
        auto decoded = decodeGraphKey(key);
        ASSERT_TRUE(decoded);
        EXPECT_EQ(decoded->family, test.family);
        EXPECT_EQ(decoded->kind, test.kind);
        ASSERT_EQ(decoded->components.size(), test.components.size());
        for (std::size_t n = 0; n < test.components.size(); ++n) {
            EXPECT_EQ(decoded->components[n], test.components[n]);
            const std::vector<std::string_view> prefix(test.components.begin(), test.components.begin() + n);
            EXPECT_TRUE(key.starts_with(graphKeyPrefix(test.family, test.kind, prefix)));
        }
        EXPECT_EQ(key, graphKeyPrefix(test.family, test.kind, test.components));
        for (const auto& previous : keys) {
            EXPECT_NE(key, previous);
        }
        keys.push_back(std::move(key));
    }
}

TEST(GraphKeyCodecTest, RejectsInvalidFamiliesAritiesAndTruncatedKeys) {
    EXPECT_THROW(graphKey(GraphKeyFamily::index, GraphKeyKind::label, {"x"}), std::invalid_argument);
    EXPECT_THROW(graphKey(GraphKeyFamily::index, GraphKeyKind::edge, {}), std::invalid_argument);
    EXPECT_THROW(graphKeyPrefix(GraphKeyFamily::index, GraphKeyKind::edge, {"a", "b"}), std::invalid_argument);
    auto key = graphKey(GraphKeyFamily::index, GraphKeyKind::out, {"a", "b"});
    for (std::size_t n = 0; n < key.size(); ++n) {
        EXPECT_FALSE(decodeGraphKey(std::string_view(key).substr(0, n)));
    }
    key.push_back('x');
    EXPECT_FALSE(decodeGraphKey(key));
    EXPECT_FALSE(decodeGraphKey("graph:out:a:b"));
    key = graphKey(GraphKeyFamily::index, GraphKeyKind::out, {"a", "b"});
    key[9] = '\xff';
    EXPECT_FALSE(decodeGraphKey(key));
    key = graphKey(GraphKeyFamily::index, GraphKeyKind::out, {"a", "b"});
    key[11] = '\xff';
    EXPECT_FALSE(decodeGraphKey(key));
}
