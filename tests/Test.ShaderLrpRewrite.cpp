#ifndef RELEASE
#include <gtest/gtest.h>
#include "ShaderLrpRewrite.hpp"

#include <tuple>

namespace {
const uint32_t PS_2_0 = 0xFFFF0200, PS_1_4 = 0xFFFF0104, END = 0x0000FFFF;
const uint32_t LRP = 0x04000012, ADD = 0x03000002, MAD = 0x04000004, MOV = 0x02000001;
const uint32_t PREDICATED = 1u << 28;

const uint32_t R0_DST = 0x800F0000, R11_DST = 0x800F000B, OC0_DST = 0x800F0800;
const uint32_t R0 = 0x80E40000, R1 = 0x80E40001;
const uint32_t C0 = 0xA0E40000, V0 = 0x90E40000, V1 = 0x90E40001;
const uint32_t NEG = 1u << 24, BIAS = 2u << 24, ABS = 11u << 24, ABSNEG = 12u << 24;

std::vector<uint32_t> shader(uint32_t version, std::vector<uint32_t> body) {
    body.insert(body.begin(), version);
    body.push_back(END);
    return body;
}

std::vector<uint32_t> lerpToColor(uint32_t version = PS_2_0, uint32_t lrp = LRP, uint32_t c = V1) {
    return shader(version, { lrp, R0_DST, C0, V0, c, MOV, OC0_DST, R0 });
}

TEST(ShaderLrpRewrite, LrpBecomesAddIntoTheNextFreeTempThenMad) {
    std::vector<uint32_t> out;

    ASSERT_TRUE(rewriteShaderLrp(&lerpToColor()[0], out));

    EXPECT_EQ(shader(PS_2_0, { ADD, 0x800F0001, V0, V1 | NEG,
                               MAD, R0_DST, C0, R1, V1,
                               MOV, OC0_DST, R0 }), out);
}

class NegatedThirdOperand : public ::testing::TestWithParam<std::tuple<uint32_t, uint32_t>> {};

TEST_P(NegatedThirdOperand, AddSubtractsTheThirdOperand) {
    const uint32_t modifier = std::get<0>(GetParam()), negated = std::get<1>(GetParam());
    std::vector<uint32_t> out;

    ASSERT_TRUE(rewriteShaderLrp(&lerpToColor(PS_2_0, LRP, V1 | modifier)[0], out));

    EXPECT_EQ(V1 | negated, out[4]);
}

INSTANTIATE_TEST_CASE_P(SourceModifiers, NegatedThirdOperand, ::testing::Values(
    std::make_tuple(0u, NEG), std::make_tuple(NEG, 0u),
    std::make_tuple(ABS, ABSNEG), std::make_tuple(ABSNEG, ABS)));

class LeftAlone : public ::testing::TestWithParam<std::vector<uint32_t>> {};

TEST_P(LeftAlone, ShaderIsNotRewritten) {
    std::vector<uint32_t> out;

    EXPECT_FALSE(rewriteShaderLrp(&GetParam()[0], out));
}

INSTANTIATE_TEST_CASE_P(Shaders, LeftAlone, ::testing::Values(
    shader(PS_2_0, { MOV, OC0_DST, C0 }),                           // no lrp
    lerpToColor(PS_2_0, LRP | PREDICATED),                          // predicated lrp
    lerpToColor(PS_2_0, LRP, V1 | BIAS),                            // third operand cannot be negated
    lerpToColor(PS_1_4),                                            // before ps_2_0
    shader(PS_2_0, { MOV, R11_DST, C0, LRP, R0_DST, C0, V0, V1 })   // no free temp register
));
}
#endif // NOT RELEASE
