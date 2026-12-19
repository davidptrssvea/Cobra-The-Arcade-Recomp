"""Keep host-backed paths on VFS and send HDD/PFS descriptors to CBR2's FILEIO."""

import re

def require(test, message):
    if not test:
        raise ValueError(f'Unexpected CBR2 translation near {message}')

# Keep the inherited diagnostic tag exactly as it was in the two validated
# binaries. All routing targets below refer to CBR2 World B.

FD_HOOKS = {
    'sub_0017C678_0x17c678': ('17C678', 'sceClose'),
    'sub_0017C7F0_0x17c7f0': ('17C7F0', 'sceLseek'),
    'sub_0017CA30_0x17ca30': ('17CA30', 'sceRead'),
    'sub_0017CCA0_0x17cca0': ('17CCA0', 'sceWrite'),
    'sub_0017CF60_0x17cf60': ('17CF60', 'sceIoctl'),
    'sub_0017D2E8_0x17d2e8': ('17D2E8', None),
    'sub_0017EA50_0x17ea50': ('17EA50', None),
}


def insert(code, anchor, statement):
    require(code.count(anchor) == 1, anchor)
    return code.replace(anchor, statement + anchor, 1)


def route_file_io(name, code):
    dispatch = '    switch (ctx->pc) {'
    if name == 'sub_0017C3E8_0x17c3e8':
        code = insert(code, dispatch, '''    if (ctx->pc == 0x17C3E8u)
    {
        char device[4]{};
        const uint32_t path = GPR_U32(ctx, 4);
        if (path)
        {
            for (unsigned index = 0; index < 3; ++index)
            {
                device[index] = static_cast<char>(READ8(path + index));
                if (device[index] == '\\0')
                    break;
            }
        }
        const bool onDisk = (device[0] == 'h' && device[1] == 'd' && device[2] == 'd') ||
                            (device[0] == 'p' && device[1] == 'f' && device[2] == 's');
        if (!onDisk)
        {
            ctx->pc = GPR_U32(ctx, 31);
            ps2_stubs::sceOpen(rdram, ctx, runtime);
            return;
        }
        char onDiskPath[128]{};
        for (unsigned index = 0; index + 1 < sizeof(onDiskPath); ++index)
        {
            onDiskPath[index] = static_cast<char>(READ8(path + index));
            if (onDiskPath[index] == '\\0')
                break;
        }
        std::fprintf(stderr, "[TC4 FILEIO] native %.3s open %s\\n", device, onDiskPath);
    }
''')
        return insert(code, '    // 0x17c670: 0x3e00008  jr          $ra', '''    if (GPR_S32(ctx, 2) >= 0)
        SET_GPR_S32(ctx, 2, static_cast<int32_t>(GPR_U32(ctx, 2) | 0x20000000u));
''')
    if name in FD_HOOKS:
        address, service = FD_HOOKS[name]
        fallback = f'''        else
        {{
            ctx->pc = GPR_U32(ctx, 31);
            ps2_stubs::{service}(rdram, ctx, runtime);
            return;
        }}
''' if service else ''
        return insert(code, dispatch, f'''    if (ctx->pc == 0x{address}u)
    {{
        const uint32_t descriptor = GPR_U32(ctx, 4);
        if ((descriptor & 0xE0000000u) == 0x20000000u)
            SET_GPR_U32(ctx, 4, descriptor & ~0x20000000u);
{fallback}    }}
''')
    return code


def fix(code):
    # VCALLMSR reads CMSAR0, a control register outside the 16 general VI registers.
    code = code.replace("ctx->vi[27] & 0x1FF", "ctx->vu0_cmsar0 & 0x1FF")
    # VF0 is hardwired to (0, 0, 0, 1). Keep the source read, including for LQC2.
    code = code.replace("ctx->vu0_vf[0] = ", "(void)")
    # LQ and SQ silently clear the low address bits. COP2 quadword transfers
    # use a separate alignment rule and keep the original address here.
    code = re.sub(r"(// 0x[0-9a-f]+: 0x[0-9a-f]+  (?:lq|sq)\s[^\n]*\n"
                  r"(?: +ctx->pc = 0x[0-9a-f]+u;\n)?[^\n]*?\b(?:READ|WRITE)128\()ADD32\(",
                  r"\g<1>~15u & ADD32(", code)
    return code


def adapt(b,code):
 def at(pc,expr):
  nonlocal code
  needle=f'ctx->pc = 0x{pc:x}u;'
  require(needle in code,needle)
  code=code.replace(needle,needle+' '+expr)
 if b==0xbe:
  # CBR2's one-time clock calibration compares DelayThread with VSync.
  # Native scheduling has no 1.33x PS2 clock. Supply System 256 ratio, in %.
  at(0x2fa990,'SET_GPR_U64(ctx,3,133);')
 if b==0xbb:
  # With no selected card, preserve the stand-alone cabinet startup.
  key='void sub_002ECC30_0x2ecc30(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {'
  require(code.count(key)==1,key)
  shared="""
using CbrReader = int (*)(uint8_t*, uint32_t);
static CbrReader cbrReader = nullptr;
extern "C" __declspec(dllexport) void cbrAttachCard(CbrReader device) {
    cbrReader = device;
}
"""
  code=code.replace('// Function: ',shared+'// Function: ',1)
  code=code.replace(key,key+"""
    if (cbrReader && ctx->pc == 0x2ecc30u) {
        const auto status = cbrReader(rdram, GPR_U32(ctx, 28));
        SET_GPR_S32(ctx, 2, status);
        ctx->pc = GPR_U32(ctx, 31);
        return;
    }
""")
  # The virtual reader already supplied the response. Do not fetch a second UART reply.
  at(0x2ec9fc,'if (cbrReader) goto label_2eca5c;')
  at(0x2ee400,'if (!cbrReader) FAST_WRITE8(0xCF4E23u, 2);')
 return code


def pair(code):
    key='void sub_0025D870_0x25d870(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {'
    require(code.count(key)==1,key)
    code='#define CBR_PAIR_EXPORT\n#include "localpair.hpp"\n#undef EXCEPTION_BREAKPOINT\n'+code.replace(key,key+"""
    cbrpair::exchange(rdram,GPR_U32(ctx,28));
    SET_GPR_S32(ctx,2,0);
    ctx->pc=GPR_U32(ctx,31);
    return;
""")
    return code
