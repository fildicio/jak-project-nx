#include "kdgo.h"

#include <cstring>

#include "common/log/log.h"
#include "common/versions/versions.h"

#include "game/common/dgo_rpc_types.h"
#include "game/common/loader_rpc_types.h"
#include "game/common/play_rpc_types.h"
#include "game/common/player_rpc_types.h"
#include "game/common/ramdisk_rpc_types.h"
#include "game/common/str_rpc_types.h"
#include "game/kernel/common/Ptr.h"
#include "game/kernel/common/kprint.h"
#include "game/runtime.h"
#include "game/sce/sif_ee.h"

#if defined(__SWITCH__)
#include <fcntl.h>
#include <unistd.h>
#include "game/switch/boot_log.h"

static void boot_log_kdgo(const char* msg) {
  switch_boot_log(msg);
}
#endif

// Jak 1-3 bind channels 0-5, Jak X binds 1-6.
constexpr s32 NUMBER_OF_RPC_CHANNELS = 7;
ee::sceSifClientData
    cd[NUMBER_OF_RPC_CHANNELS];  //! client data for each IOP Remove Procedure Call.
u32 sShowStallMsg;           //! setting to show a "stalled on iop" message
u16 x[8];                    //! stupid temporary for storing a message
u32 sMsgNum;                 //! Toggle for double buffered message sending.

// Jak X only
bool IOP_RUNNING_W;
static bool RPC_Initialized_G;

namespace {
typedef void EndFunctionType(int idk1, int idk2);

struct RpcCallEndFunctionArg_W {
  int sema_id;
  void* callback;
  int third;
  int fourth;
};
RpcCallEndFunctionArg_W RpcCallEndFunctionArgs_W[NUMBER_OF_RPC_CHANNELS];

int RpcCallEndFunction_W(RpcCallEndFunctionArg_W* arg) {
  if (arg == nullptr) {
    return -1;
  }
  if (arg->callback) {
    ((EndFunctionType*)arg->callback)(arg->third, arg->fourth);
  }
  // FIXME (upstream): iSignalSema(arg->sema_id)
  return 0;
}
}  // namespace

void kdgo_init_globals() {
  memset(x, 0, sizeof(x));
  memset(cd, 0, sizeof(cd));
  sShowStallMsg = 1;
  // reset with cd, so a runtime restart can bind again (Jak X refuses a second InitRPC).
  RPC_Initialized_G = false;
  IOP_RUNNING_W = false;
}

/*!
 * Call the given RPC with the given function number and buffers.
 * In Jak X, the arguments are checked first and errors are written out.
 */
s32 RpcCall(s32 rpcChannel,
            u32 fno,
            bool async,
            void* sendBuff,
            s32 sendSize,
            void* recvBuff,
            s32 recvSize,
            void* callback) {
  if (g_game_version != GameVersion::JakX) {
    return sceSifCallRpc(&cd[rpcChannel], fno, async, sendBuff, sendSize, recvBuff, recvSize,
                         nullptr, nullptr);
  }

  if (rpcChannel >= NUMBER_OF_RPC_CHANNELS) {
    MsgErr("dkernel: RpcCall() error; invalid port id %d\n", rpcChannel);
  } else if ((u32)sendSize >= 0xffff1 || recvSize < 0 || recvSize >= 0xffff1) {
    MsgErr("dkernel: RpcCall() error; invalid send/receive sizes (ssize=%d rsize=%d)\n",
           (s32)sendSize, recvSize);
  } else if (sendSize > 0 && sendBuff == nullptr) {
    MsgErr("dkernel: RpcCall() error; NULL send buffer (secv=0x%08x ssize=%d)\n", sendBuff,
           sendSize);
  } else if (recvSize > 0 && recvBuff == nullptr) {
    MsgErr("dkernel: RpcCall() error; NULL receive buffer (recv=0x%08x rsize=%d)\n", recvBuff,
           recvSize);
  } else if ((uintptr_t)sendBuff & 0xf) {
    MsgErr("dkernel: RpcCall() error; misaligned send buffer (send=0x%08x ssize=%d)\n", sendBuff,
           sendSize);
  } else if ((uintptr_t)recvBuff & 0xf) {
    MsgErr("dkernel: RpcCall() error; misaligned receive buffer (recv=0x%08x rsize=%d\n", recvBuff,
           recvSize);
  } else {
    // FIXME (upstream): WaitSema(RpcCallEndFunctionArgs_W[rpcChannel].sema_id);
    RpcCallEndFunctionArgs_W[rpcChannel].callback = callback;
    RpcCallEndFunctionArgs_W[rpcChannel].fourth = 0;
    RpcCallEndFunctionArgs_W[rpcChannel].third = 0;
    return sceSifCallRpc(&cd[rpcChannel], fno, (int)async, sendBuff, sendSize, recvBuff, recvSize,
                         (void*)RpcCallEndFunction_W, &RpcCallEndFunctionArgs_W[rpcChannel]);
  }
  return -1;
}

namespace {
struct GoalStackArgs {
  u64 args[8];
  template <typename T>
  T get_as(int i) {
    static_assert(sizeof(T) <= 8, "arg size");
    T result;
    memcpy(&result, args + i, sizeof(T));
    return result;
  }
};
}  // namespace

/*!
 * GOAL Wrapper for RpcCall.
 */
u64 RpcCall_wrapper(void* _args) {
  GoalStackArgs* args = (GoalStackArgs*)_args;
  auto rpcChannel = args->get_as<s32>(0);
  auto fno = args->get_as<u32>(1);
  auto async = args->get_as<u32>(2);
  auto send_buff = args->get_as<u64>(3);
  auto send_size = args->get_as<s32>(4);
  auto recv_buff = args->get_as<u64>(5);
  auto recv_size = args->get_as<s32>(6);
  return sceSifCallRpc(&cd[rpcChannel], fno, async, Ptr<u8>(send_buff).c(), send_size,
                       Ptr<u8>(recv_buff).c(), recv_size, nullptr, nullptr);
}

/*!
 * Check if the given RPC is busy, by channel.
 */
u32 RpcBusy(s32 channel) {
  if (g_game_version == GameVersion::JakX && channel >= NUMBER_OF_RPC_CHANNELS) {
    return 1;
  }
  return sceSifCheckStatRpc(&cd[channel].rpcd);
}

/*!
 * Wait for an RPC to not be busy. Prints a stall message if sShowStallMsg is true and we have
 * to wait on the IOP.  Stalling here is bad because it means the rest of the game can't run.
 */
void RpcSync(s32 channel) {
  const bool jakx = g_game_version == GameVersion::JakX;
  if (jakx && channel >= NUMBER_OF_RPC_CHANNELS) {
    MsgErr("dkernel: RpcSync() error; invalid port id %d\n", channel);
  }
  if (RpcBusy(channel)) {
#if defined(__SWITCH__)
    {
      char buf[64];
      snprintf(buf, sizeof(buf), "[RpcSync] entering busy-wait, channel=%d\n", channel);
      boot_log_kdgo(buf);
    }
#endif
    if (sShowStallMsg) {
      if (jakx) {
        Msg(6, "dkernel: RpcSync() warning; port #%d stalled; waiting...\n", channel);
      } else {
        Msg(6, "STALL: [kernel] waiting for IOP on RPC port #%d\n", channel);
      }
    }
    while (RpcBusy(channel)) {
      // an attempt to avoid spamming SIF?
      u32 i = 0;
      while (i < 1000) {
        i++;
      }
    }
    if (jakx && sShowStallMsg) {
      Msg(6, "dkernel: RpcSync(); port #%d acquired\n", channel);
    }
  }
}

/*!
 * Setup an RPC.
 */
u32 RpcBind(s32 channel, s32 id) {
  while (true) {
    if (sceSifBindRpc(&cd[channel], id, 1) < 0) {
      MsgErr("Error: RpcBind failed on port #%d [%4.4X]\n", channel, id);
      return 1;
    }
    Msg(6, "kernel: RPC port #%d started [%4.4X]\n", channel, id);
    //    FlushCache(0);
    // In Jak 2 they do a sceSifCheckStatRpc, but we can just skip that.

    // this was not optimized out in Jak 1, but is _almost_ optimized out in Jak 2 and later.
    u32 i = 0;
    while (i < 10000) {
      i++;
    }

    if (cd[channel].serve) {
      break;
    }
    Msg(6, "kernel: RPC port #%d not responding.\n", channel);
    // it might seem like looping here is a bad idea (unclear if sceSifBindRpc can be called
    // multiple times!) but this actually happens sometimes, at least on development hardware!
    // (also, it's not clear that the "serve" field having data in it really means anything - maybe
    // the sceSifBindRpc doesn't wait for the connection to be fully set up?  This seems likely
    // because they had to put that little delay in there before checking.)
  }
  return 0;
}

/*!
 * Setup all RPCs
 */
s32 InitRPC() {
  const bool jakx = g_game_version == GameVersion::JakX;
  if (jakx) {
    if (RPC_Initialized_G) {
      MsgErr("dkernel: InitRPC() error; multiple initializations attempted");
      return -1;
    }
    for (auto& arg : RpcCallEndFunctionArgs_W) {
      arg.sema_id = -1;
      arg.callback = nullptr;
      arg.third = 0;
      arg.fourth = 0;
    }
  }

  if (!RpcBind(PLAYER_RPC_CHANNEL[g_game_version], PLAYER_RPC_ID[g_game_version]) &&
      !RpcBind(LOADER_RPC_CHANNEL[g_game_version], LOADER_RPC_ID[g_game_version]) &&
      !RpcBind(RAMDISK_RPC_CHANNEL[g_game_version], RAMDISK_RPC_ID[g_game_version]) &&
      !RpcBind(DGO_RPC_CHANNEL[g_game_version], DGO_RPC_ID[g_game_version]) &&
      !RpcBind(STR_RPC_CHANNEL[g_game_version], STR_RPC_ID[g_game_version]) &&
      !RpcBind(PLAY_RPC_CHANNEL[g_game_version], PLAY_RPC_ID[g_game_version])) {
    if (jakx) {
      RPC_Initialized_G = true;
    }
    return 0;
  }
  if (jakx) {
    return -1;
  }
  lg::print("Entering endless loop ... please wait\n");
  for (;;) {
  }
}

/*!
 * Send a message to the IOP to stop it.
 */
int StopIOP() {
  if (g_game_version == GameVersion::JakX) {
    if (Is_RPC_Initialized_G() && IOP_RUNNING_W) {
      // the real message is not sent in the port.
      IOP_RUNNING_W = false;
      lg::print("IOP shut down\n");
    }
    return 0;
  }

  x[2] = 0x14;  // todo - this type and message
  //  RpcSync(PLAYER_RPC_CHANNEL);
  //  RpcCall(PLAYER_RPC_CHANNEL, 0, false, x, 0x50, nullptr, 0);
  lg::print("IOP shut down\n");
  //  sceDmaSync(0x10009000, 0, 0);
  lg::print("DMA shut down\n");
  return 0;
}

/*!
 * Load the TEST.DGO file.
 * Presumably used for debugging DGO loads.
 * We don't have the TEST.DGO file, so this isn't very useful.
 *
 * DONE,
 * EXACT,
 * UNUSED
 */
void LoadDGOTest() {
  ASSERT_NOT_REACHED();  // no longer supported.
  /*
  u32 lastObject = 0;

  // backup show stall message and set it to false
  // EE will be loading DGO in a loop, so it will always be stalling
  // no need to print it.
  u32 lastShowStall = sShowStallMsg;
  sShowStallMsg = 0;

  // pick somewhat arbitrary memory to load the DGO into
  BeginLoadingDGO("TEST.DGO", Ptr<u8>(0x4800000), Ptr<u8>(0x4c00000), Ptr<u8>(0x4000000));
  while (true) {
    // keep trying to load.
    Ptr<u8> dest_buffer(0);
    do {
      dest_buffer = GetNextDGO(&lastObject);
    } while (!dest_buffer.offset);

    // print the name of the object we loaded, its destination, and its size.
    Msg(6, "Loaded %s at %8.8X length %d\n", (dest_buffer + 4).cast<char>().c(), dest_buffer.offset,
        *(dest_buffer.cast<u32>()));
    if (lastObject) {
      break;
    }

    // okay to load the next one
    ASSERT(false);  // this is different per version, annoyingly. This function is unused though,
    // so let's be lazy for now...
    // ContinueLoadingDGO(Ptr<u8>(0x4000000));
  }

  sShowStallMsg = lastShowStall;
   */
}

bool setStallMsg_GW(bool show) {
  bool old_show = sShowStallMsg;
  sShowStallMsg = show;
  return old_show;
}

bool Is_RPC_Initialized_G() {
  return RPC_Initialized_G;
}
