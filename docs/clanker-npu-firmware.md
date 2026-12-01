# AN7583 NPU 固件说明(HG5580A / HG5380A)

这一页解释两件事:为什么这两块板子不能用厂商的 NPU 固件,以及 `an7583_npu_rv32_clanker.bin`
/ `an7583_npu_data_clanker.bin` 是怎么来的。

## 一、为什么 NPU 必须打开

NPU 是硬件流卸载(FOE / PPE flow offload)的前置条件。`airoha_ppe_setup_tc_block_cb()`
里有这么一段:

```c
if (!eth->npu)
        err = airoha_ppe_offload_setup(eth);
```

`eth->npu` 只在 `airoha_ppe_npu_get()` 成功后才会被赋值,而它要求 NPU 平台设备
probe 成功。板级 DTS 把 `&npu` 关掉时,`eth->npu` 永远是 NULL,于是:

- `flow_offloading_hw=1` 建立不起来,硬件流表用不了;
- 每来一个新流都会在 `flow_offload_mutex` 下重试一次,大量 kworker 卡在 D 状态。

实测(本板,双核 A53):

| | NPU 关闭 | NPU 正常 |
|---|---|---|
| 转发上限 | 约 600 Mbit/s(CPU 已占 85% 以上) | 不再受 CPU 限制 |
| 400 Mbit/s 时 CPU 空闲 | — | 96 ~ 97% |
| `/proc/net/nf_conntrack` | 无 `[HW_OFFLOAD]` | 有 `[HW_OFFLOAD]` |
| 新流涌入时的 D 状态进程 | 63 个,loadavg 一度 124 | 0 个,loadavg 0.0x |

## 二、为什么厂商固件不能用

厂商固件 `airoha/an7583_npu_rv32.bin`(镜像里自带,85,432 字节)在**这块板子上会复位整个 SoC**。

它的 RISC-V 代码里有这些字符串:

```
got Chip id(%x)
Chip id(%x) does not support NPU Wifi Offload!!!
unknown chipid, module load fail!
REBOOTING...
```

它读芯片 ID 查一张 package 能力表,查不到就写 `0x1FB00040 = 0x80000001` 复位 SoC。

本机的芯片标识(用打了调试打印的固件实测):

```
[C3][chip] id=0x00100000 fam=16 variant=0x02019083 rev=19
[C3]unknown chipid, module load fail!
[C3]REBOOTING... [hg5580a-test: SoC reset suppressed]
```

- `CHIP_ID_REG      = 0x1FB00064` → `fam = 值 >> 16` = **16**
- `CHIP_VARIANT_REG = 0x1FB00284` → `rev = ((值 >> 3) & 0x10) | (值 & 0xF)` = **19**

厂商固件的表里 fam=16 有 rev 0–13、16、18、21、22、28,**唯独没有 19**。

失败现象非常隐蔽:**内核已经完整跑到 `init: - preinit -`(约 3.5 秒)之后才重启,
没有任何 oops、没有任何内核报错**。复位是固件自己发起的,内核驱动没法拦截,所以
从 `dmesg` / 串口内核日志里完全看不出原因 —— 只有当 NPU 固件自己的打印被打开之后,
才能看到上面那三行。这正是这个 bug 被反复误判成"驱动问题""看门狗问题"的原因。

## 三、ClankerNPU 是什么(**署名**)

这一节是整份文档最应该先看的部分。

本项目的 NPU 固件**不是我写的**,来自 **ClankerNPU** 项目 —— 一份 AN7552 /
AN7581 / AN7583 NPU 的裸机(bare-metal)固件实现。**这项工作的功劳属于它的作者**:

| | 仓库 | 作者 | 说明 |
|---|---|---|---|
| **原始仓库** | [ClankerConstruction/ClankerNPU](https://github.com/ClankerConstruction/ClankerNPU) | **ClankerConstruction** | 固件本体,22 star / 11 fork |
| **衍生 fork** | [Sirherobrine23/ClankerNPU](https://github.com/Sirherobrine23/ClankerNPU) | **Sirherobrine23**(Matheus Sampaio Queiroga) | 上游的 fork,补了 Gitea 构建工具链 |

再次感谢 **ClankerConstruction** 与 **Sirherobrine23** 把这份固件开源出来,
并感谢他们持续补充 AN7581 / AN7583 的芯片支持 —— 没有他们的工作,这两块板子的
硬件流卸载根本无从谈起。

本项目相对他们的仓库只做了**很小**的增量(见第四节):给能力表补一个 `rev == 19`
的条目,以及在调试期临时关掉"复位 SoC"和"屏蔽打印"两处逻辑。

我这份固件是从**原始仓库**构建的;两者在我们改动的三个 C 文件上**完全一致**
(fork 相对上游只多了一个提交,改动局限在 `Makefile` / `.clangd` /
`.gitea/workflows` / `npu_config.h`)。

可以用 `riscv64-unknown-elf-gcc` 自己编译:

编译(本项目实测通过的配置):

```sh
# 依赖:gcc-riscv64-unknown-elf(实测 14.2.0+19)
make SOC=AN7583 WIFI=NOWIFI
# 产物:
#   build/AN7583_NOWIFI/npu_rv32.bin   29,564 B  → DRAM,占 2 MB 的 1.41%
#   build/AN7583_NOWIFI/npu_data.bin      336 B  → NPU 本地 SRAM,占 64 KB 的 10.44%
```

`WIFI=NOWIFI` 是给没有 Airoha 无线芯片的板子用的。AN7583 的 NPU 有两类用途:
转发隧道卸载(`npu_tunnel_offload`,硬件流表)和无线卸载。**HG5580A / HG5380A 上
没有 Airoha 无线芯片,只需要前者**,所以 NOWIFI 变体正合适。

## 四、为了在本机跑起来,对 ClankerNPU 打了三处补丁

### 1. 查表补上本机的 rev(必须)

`npu_ppe.c` 的能力表原本 31 项已满,加一项并把哨兵后移:

```c
struct { u32 match; u8 caps; } tbl[33];      /* 原为 tbl[32] */
...
/* hg5580a: HG5580A reports fam 16 rev 19, which the table lacked.
 * caps 0x1F keeps every port powered, same as the neighbouring
 * rev 16/18/22 entries. */
tbl[31] = (__typeof__(tbl[0])){ fam == 16 && rev == 19, 0x1F };
tbl[32].match = (u32)-1;

if (idx > 32)                                 /* 原为 idx > 31 */
        return -1;
```

`caps = 0x1F` 与相邻的 rev 16/18/22 一致,含义是所有端口保持上电,不触发
`port_off` 钩子(本板 USB 是活的,不能被关掉)。

### 2. 禁止复位 SoC(仅测试期需要)

`npu_main.c` 的 `npu_reboot()` 里:

```c
REG32(0x1FB00040) = 0x80000001;   /* 复位整个 SoC */
```

改成打印一行然后停车:

```c
npu_printf("REBOOTING... [hg5580a-test: SoC reset suppressed]\n");
for (;;) ;
```

**注意**:补上 rev 19 之后这条路径本来就不会再走到。保留它是为了在下一次遇到
未知芯片时,最坏结果是"NPU 不工作但板子照常启动",而不是重启循环。

### 3. 打开固件自己的打印(仅测试期需要)

`npu_printf.c` 开头:

```c
if (REG32(NPU_MIB(21)) != 0)
        return 0;                 /* 主机要求静默 */
```

主机驱动 probe 时会写 `MIB(21) = 1`,所以原版在这块板子上**一个字都不会输出**。
调试期间把它去掉,NPU 的打印就会直接送到主机串口(`NPU_UART_BASE = 0x1FBF0000`,
正是主机的 `ttyS0`,115200)。上面那段 `[chip]` 诊断就是这么拿到的。

正式固件可以恢复这两处补丁(2、3),只保留第 1 处。

## 五、授权状态(重要,请务必阅读)

**ClankerConstruction/ClankerNPU 与 Sirherobrine23/ClankerNPU 两个仓库都没有
LICENSE 文件**,也都没有 release、没有 tag。按默认规则这意味着"保留所有权利"。

我在署名之外必须把这一点讲清楚,否则会连累上面那两位作者:

- 这份固件**只适合自己构建、自己使用**;
- **不要**把它当作 OpenWrt / ImmortalWrt 的通用固件对外分发;
- 如果要向上游提交,正确做法是**先请 ClankerNPU 的作者加上明确的开源授权**
  (或者把固件做成"由用户自行构建"的独立包),而不是直接把二进制塞进内核的
  固件目录;
- 我在本项目的两个仓库里放这份 blob,是为了让自己和朋友能直接复现已经验证过的
  结果;**如果你要二次分发,请先取得作者许可**。

如果需要干净地绕开这个问题,替代方案是:板级 DTS 只保留
`status = "okay"` 与 `firmware-name`,固件由使用者按第三节的步骤自行编译放进
`/lib/firmware/airoha/`。固件缺失时驱动 probe 会失败并**干净地回退**
(`eth->npu` 保持 NULL,只是没有硬件卸载,不会重启),是一条安全的降级路径。

## 六、装进镜像的方式

固件通过**板级 DTS 的 `firmware-name`** 指定,驱动
`airoha_npu_load_firmware_from_dts()` 读这个属性,数组正好两个元素:
`[0]` 是 rv32 代码(加载到 DRAM),`[1]` 是 data 段(加载到 NPU 本地 SRAM)。

```dts
&npu {
	status = "okay";
	firmware-name = "airoha/an7583_npu_rv32_clanker.bin",
			"airoha/an7583_npu_data_clanker.bin";
};
```

两个文件放在 `target/linux/airoha/base-files/lib/firmware/airoha/`。
**厂商的固件没有被删除**(`an7583_npu_rv32.bin` / `an7583_npu_data.bin` 仍在),
想切回厂商固件只需要改 DTS 里的 `firmware-name`。

## 七、验证 NPU 是否真的在工作

```sh
# 1) 驱动有没有认到 NPU(r13 那种没打开 NPU 的版本这里是 1724 次)
dmesg | grep -c "cannot find device node npu"

# 2) PPE 有没有挂上 NPU —— 最关键的一行
cat /sys/kernel/debug/ppe/config
#   npu_attached: 1

# 3) 硬件流表里的条目(BND = 已绑定进硬件)
cat /sys/kernel/debug/ppe/entries

# 4) conntrack 里应该是 [HW_OFFLOAD](软件卸载只显示 [OFFLOAD])
grep HW_OFFLOAD /proc/net/nf_conntrack | head

# 5) 转发时看 CPU:空闲率高才说明流量没走 CPU
cat /proc/loadavg
```

串口上 NPU 启动成功的标志:

```
[C0]  bite my shiny metal NPU
[C0]core freq at 720 MHz
[C0]NPU Version: TLB7.8.0.0_v003.NOWIFI.nogit
[C0]NPU cluster 20220707: cores enabled ff, running 3f     ← 6 个 hart 在跑
```

`running 3f` = 二进制 `111111` = 6 核,对应 AN7583 的 6 个 hart。

## 八、内存占用

NPU 只需要 `npu-binary@84000000` 这一个 reserved-memory 区(10 MiB,`no-map`)。

`an7581-npu-wlan.dtsi` 里的 `npu_pkt` / `npu_txpkt` / `npu_txbufid` / `npu_ba`
**是无线卸载专用的,不跑 Airoha 无线芯片的板子不能保留**——该文件开头的注释就是
这么写的("the NPU needs the binary region alone")。这两块板子都没有 Airoha 无线
芯片,所以只保留 binary 区。
