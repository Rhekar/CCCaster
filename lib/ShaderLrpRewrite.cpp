#include "ShaderLrpRewrite.hpp"

// Token layout from the Direct3D 9 shader bytecode format (d3d9types.h).
namespace
{

const uint32_t OpcodeMask = 0xFFFF;
const uint32_t OpAdd = 2;
const uint32_t OpMad = 4;
const uint32_t OpLrp = 18;
const uint32_t OpDcl = 31;
const uint32_t OpDefB = 47;
const uint32_t OpDefI = 48;
const uint32_t OpDef = 81;
const uint32_t OpComment = 0xFFFE;
const uint32_t OpEnd = 0xFFFF;

const uint32_t LengthShift = 24;
const uint32_t LengthMask = 0x0F000000;
const uint32_t CommentLengthShift = 16;
const uint32_t CommentLengthMask = 0x7FFF0000;
const uint32_t Predicated = 1u << 28;

const uint32_t ParameterBit = 0x80000000;
const uint32_t RegisterNumberMask = 0x7FF;
const uint32_t WriteMask = 0x000F0000;
const uint32_t PartialPrecision = 2u << 20;
const uint32_t IdentitySwizzle = 0xE4u << 16;

const uint32_t SourceModifierMask = 0x0F000000;
const uint32_t ModNone = 0u << 24;
const uint32_t ModNegate = 1u << 24;
const uint32_t ModAbs = 11u << 24;
const uint32_t ModAbsNegate = 12u << 24;

// Bytecode is read until its end token; this bounds a corrupt shader.
const size_t MaxTokens = 1 << 16;

unsigned registerType ( uint32_t token )
{
    return ( ( token >> 28 ) & 7 ) | ( ( token >> 8 ) & 0x18 );
}

bool isTempRegister ( uint32_t token )
{
    return ( token & ParameterBit ) && registerType ( token ) == 0;
}

// -x for a source operand, or false when its modifier has no negated form.
bool negateSource ( uint32_t token, uint32_t& negated )
{
    const uint32_t modifier = token & SourceModifierMask;
    uint32_t flipped;

    if ( modifier == ModNone )
        flipped = ModNegate;
    else if ( modifier == ModNegate )
        flipped = ModNone;
    else if ( modifier == ModAbs )
        flipped = ModAbsNegate;
    else if ( modifier == ModAbsNegate )
        flipped = ModAbs;
    else
        return false;

    negated = ( token & ~SourceModifierMask ) | flipped;
    return true;
}

} // namespace

bool rewriteShaderLrp ( const uint32_t *code, std::vector<uint32_t>& out )
{
    out.clear();

    const uint32_t version = code[0];
    const unsigned major = ( version >> 8 ) & 0xFF;
    const unsigned minor = version & 0xFF;

    // Pixel shaders with instruction lengths in their tokens only
    if ( ( version >> 16 ) != 0xFFFF || major < 2 )
        return false;

    // First pass: find the highest temp register and check every lrp can be rewritten
    int highestTemp = -1;
    size_t lrpCount = 0;
    size_t end = 0;

    for ( size_t i = 1; i < MaxTokens; )
    {
        const uint32_t token = code[i];
        const uint32_t opcode = token & OpcodeMask;

        if ( opcode == OpEnd )
        {
            end = i;
            break;
        }

        if ( opcode == OpComment )
        {
            i += 1 + ( ( token & CommentLengthMask ) >> CommentLengthShift );
            continue;
        }

        const size_t length = ( token & LengthMask ) >> LengthShift;

        // def/defi/defb carry constant values, and dcl a declaration token, not temp registers
        if ( opcode != OpDef && opcode != OpDefI && opcode != OpDefB && opcode != OpDcl )
        {
            for ( size_t p = 1; p <= length; ++p )
            {
                if ( isTempRegister ( code[i + p] ) && int ( code[i + p] & RegisterNumberMask ) > highestTemp )
                    highestTemp = code[i + p] & RegisterNumberMask;
            }
        }

        if ( opcode == OpLrp )
        {
            uint32_t negated;
            if ( length != 4 || ( token & Predicated ) || !negateSource ( code[i + 4], negated ) )
                return false;
            ++lrpCount;
        }

        i += 1 + length;
    }

    if ( !end || !lrpCount )
        return false;

    // ps_2_0 has 12 temp registers; ps_2_x and ps_3_0 have up to 32
    const unsigned tempLimit = ( major == 2 && minor == 0 ) ? 12 : 32;
    const unsigned temp = unsigned ( highestTemp + 1 );
    if ( temp >= tempLimit )
        return false;

    // Second pass: copy, replacing each lrp
    out.reserve ( end + 1 + lrpCount * 4 );
    out.push_back ( version );

    for ( size_t i = 1; i < end; )
    {
        const uint32_t token = code[i];
        const uint32_t opcode = token & OpcodeMask;
        const size_t length = ( opcode == OpComment )
                              ? ( ( token & CommentLengthMask ) >> CommentLengthShift )
                              : ( ( token & LengthMask ) >> LengthShift );

        if ( opcode != OpLrp )
        {
            out.insert ( out.end(), code + i, code + i + 1 + length );
            i += 1 + length;
            continue;
        }

        const uint32_t dst = code[i + 1], a = code[i + 2], b = code[i + 3], c = code[i + 4];
        uint32_t negatedC;
        negateSource ( c, negatedC );

        // add rT, b, -c (only the components lrp writes, at lrp's precision)
        out.push_back ( OpAdd | ( 3u << LengthShift ) );
        out.push_back ( ParameterBit | ( dst & ( WriteMask | PartialPrecision ) ) | temp );
        out.push_back ( b );
        out.push_back ( negatedC );

        // mad dst, a, rT, c (keeps lrp's destination modifiers)
        out.push_back ( OpMad | ( 4u << LengthShift ) );
        out.push_back ( dst );
        out.push_back ( a );
        out.push_back ( ParameterBit | IdentitySwizzle | temp );
        out.push_back ( c );

        i += 1 + length;
    }

    out.push_back ( code[end] );
    return true;
}
