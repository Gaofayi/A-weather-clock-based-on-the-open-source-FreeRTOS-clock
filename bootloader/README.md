# 串口本地升级（bootloader）

## flash 怎么分的

| 区域 | 起始地址 | 大小 | 说明 |
| --- | --- | --- | --- |
| bootloader | `0x08000000` | 64KB | sector 0~3，编译出来只有 10.5KB |
| app | `0x08010000` | 448KB | sector 4~7，当前固件约 367KB |
| 固件完整标志 | `0x0807FFFC` | 4字节 | app 区最后 4 个字节，写 `0x5AA5C33C` 才算完整 |

所以固件最多只能用 `0x6FFFC` 个字节（448KB 减 4 字节），比现在还能长 80KB 左右，字库和图片再加就放不下了。

## 第一次：先用 ST-Link 烧一次 bootloader

1. 打开 `bootloader\bootloader.uvprojx`
2. Rebuild，然后 Download（F8）
3. 烧完复位，串口 115200 会打印 `===== bootloader =====`

这时候 app 区还是空的，bootloader 会自己停在升级模式等你发文件。

## 以后升级 app

1. 在 Keil 里 Build app 工程，会自动在 `mdk\Objects\` 下生成 `weather_clock.bin`
2. 把串口助手关掉（同一个 COM 口不能同时开）
3. 命令行执行：

```
python tools\upgrade_tool.py COM5 mdk\Objects\weather_clock.bin
```

看到"升级成功"就行了，板子会自己跳进新 app。

接线：USB-TTL 的 TX 接 PA10，RX 接 PA9，GND 接 GND，115200 8N1。

如果板子已经停在 bootloader 里（比如上电按住 PB0，或者 app 坏了），加 `--no-enter`：

```
python tools\upgrade_tool.py COM5 mdk\Objects\weather_clock.bin --no-enter
```

## 升级时到底发生了什么

1. 上位机往串口发 `upgrade`，app 把 RTC 备份寄存器写成 `'BOOT'`，然后软复位
2. bootloader 看到这个标志，清掉，进升级模式
3. 开始包：文件大小 + 整个文件的 CRC32，板子把用到的扇区擦掉
4. 数据包：512 字节一包，写一包回一个 ACK，上位机收不到 ACK 就重发
5. 结束包：板子自己再算一遍整个文件的 CRC32
6. CRC 对上以后，往 `0x0807FFFC` 写一个 `0x5AA5C33C`，再回 ACK，然后跳转

帧格式（两边代码里都有注释）：

```
5A A5 | 类型(1) | 包号(2) | 长度(2) | 数据(最多512) | CRC32(4)
```

## 升级到一半断电了怎么办

app 区最后 4 个字节的"固件完整"标志只有在整包 CRC 对上了才会写。
所以不管断在哪一步，那个位置都不会是 `0x5AA5C33C`：

- 擦除阶段断电：那个位置被擦成全 FF
- 写到一半断电：那个位置还没轮到写，还是全 FF
- 正在写标志时断电：写坏的值也对不上 magic

下次上电 bootloader 一看标志不对，就停在升级模式，不会跳进半截固件。
重新跑一遍上位机就行，bootloader 自己不会被擦，板子不会变砖。

因为 flag 放在 sector 7 的最后 4 个字节，而 flash 只能把 1 写成 0、不能把 0 写回 1，
所以每次升级都会强制擦一次 sector 7，保证这个位置能重新写 magic。

## 面试可能会问的几个点

**为什么用 RTC 备份寄存器传标志？**
软件复位不会清 RTC 备份域，掉电会清，正好符合"只升级一次"的需求，也不用额外占一个 flash 扇区。

**为什么不做 A/B 双区？**
512KB flash，app 就 367KB，双区要 734KB，放不下。所以用单区 + 失败重试，最坏情况停在 bootloader 重新发。

**怎么保证传输可靠？**
每包 CRC32 校验 + ACK/NAK + 包号重发；整个文件最后再核对一次 CRC32 才跳转。写 flash 的时候用一问一答，上位机没收到 ACK 不会发下一包，所以擦除和写 flash 期间串口丢字节也不会影响。

**跳转前做了什么？**
关中断、关 SysTick、清 NVIC 挂起、把 VTOR 指向 app、把 MSP 设成 app 的栈顶，然后跳到 app 的复位函数。

**怎么判断 app 是完整的？**
光看向量表的栈顶和复位函数不够——第 0 包写进去以后，前两个数就是合法的，但后面的代码可能还没传完。
所以在 app 区最后 4 个字节放一个 magic，整包 CRC 通过才写；bootloader 必须看到这个 magic 才跳转。

## 注意

- app 工程的 IROM 已经改成 `0x08010000`，**如果只烧 app 不烧 bootloader，板子不会跑**
- 用 ST-Link 烧 app 的时候，Flash Download 里不要选 Erase Full Chip，否则会把 bootloader 一起擦掉
- 用 ST-Link 直接烧 app 不会写"固件完整"标志，bootloader 不会跳；用 ST-Link 烧完以后跑一次串口升级，或者按住 PB0 进 bootloader 再升一次
- 工程配置里写的是 STM32F407VETx（512KB），如果板子其实是 ZGT6（1MB），现在这套分区照样能用，只是 app 区可以再放大
