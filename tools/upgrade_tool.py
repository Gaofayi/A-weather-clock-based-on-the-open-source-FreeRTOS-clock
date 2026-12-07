#!/usr/bin/env python
# -*- coding: utf-8 -*-
"""
bootloader串口升级上位机

用法：
    python tools\\upgrade_tool.py COM5 mdk\\Objects\\weather_clock.bin

它做的事：
1. 先往串口发 upgrade，让app自己复位进bootloader
2. 发开始包（文件大小 + 整个文件的CRC32），板子擦除app区
3. 一包512字节往下发，每包等板子回ACK，没回就重发
4. 发结束包，板子核对CRC，对了就跳进新app
"""

import argparse
import struct
import sys
import time
import zlib

try:
    import serial
except ImportError:
    print("没有装 pyserial，先执行: pip install pyserial")
    sys.exit(1)

HEAD1 = 0x5A
HEAD2 = 0xA5

CMD_START = 0x01
CMD_DATA = 0x02
CMD_END = 0x03

REPLY_OK = ord('K')
REPLY_RETRY = ord('R')
REPLY_ERROR = ord('E')

PACKET_SIZE = 512

VERBOSE = False


def echo_byte(value):
    #板子打印的日志也显示出来，只显示能看懂的可打印字符
    if VERBOSE and (value in (0x0A, 0x0D) or 0x20 <= value < 0x7F):
        sys.stdout.write(chr(value))
        sys.stdout.flush()


def build_frame(cmd, seq, data):
    #一帧：5A A5 + 类型 + 包号(2) + 长度(2) + 数据 + CRC32(4)
    head = struct.pack('<BHH', cmd, seq, len(data))
    crc = zlib.crc32(head + data) & 0xFFFFFFFF
    return bytes([HEAD1, HEAD2]) + head + data + struct.pack('<I', crc)


def wait_reply(ser, timeout):
    #等5A A5 + 状态 + 包号(2)，返回 (状态, 包号)，超时返回None
    state = 0
    status = 0
    seq_lo = 0
    deadline = time.time() + timeout

    while time.time() < deadline:
        data = ser.read(1)
        if not data:
            continue

        value = data[0]
        if state == 0:
            if value == HEAD1:
                state = 1
            else:
                echo_byte(value)      #不是帧头，那多半是板子的日志
        elif state == 1:
            if value == HEAD2:
                state = 2
            elif value != HEAD1:
                echo_byte(value)
                state = 0
        elif state == 2:
            status = value
            state = 3
        elif state == 3:
            seq_lo = value
            state = 4
        else:
            return status, seq_lo | (value << 8)

    return None


def wait_for_text(ser, text, timeout):
    #等bootloader打印出某段文字，用来确认它已经进升级模式了
    buf = b''
    deadline = time.time() + timeout

    while time.time() < deadline:
        data = ser.read(1)
        if not data:
            continue
        buf += data
        echo_byte(data[0])
        if text in buf:
            return True
        if len(buf) > 4096:
            buf = buf[-512:]

    return False


def main():
    global VERBOSE

    parser = argparse.ArgumentParser(description='串口升级STM32F407')
    parser.add_argument('port', help='串口号，比如 COM5')
    parser.add_argument('firmware', help='要烧的bin文件')
    parser.add_argument('--baud', type=int, default=115200, help='波特率，默认115200')
    parser.add_argument('--no-enter', action='store_true', help='已经手动进了bootloader，就不发upgrade了')
    parser.add_argument('-v', '--verbose', action='store_true', help='把板子打印的日志也显示出来')
    args = parser.parse_args()

    VERBOSE = args.verbose

    firmware = open(args.firmware, 'rb').read()
    if len(firmware) == 0:
        print('固件文件是空的')
        return 1

    total = len(firmware)
    crc = zlib.crc32(firmware) & 0xFFFFFFFF

    print('固件: %s' % args.firmware)
    print('大小: %d 字节 (%.1f KB)' % (total, total / 1024.0))
    print('CRC32: 0x%08X' % crc)

    with serial.Serial(args.port, args.baud, timeout=0.05) as ser:
        ser.reset_input_buffer()

        if not args.no_enter:
            print('发送 upgrade，等板子进 bootloader ...')
            ser.write(b'\r\nupgrade\r\n')
            ser.flush()

            if wait_for_text(ser, b'waiting for start frame', 6):
                print('板子已经在升级模式')
            else:
                print('没有看到 bootloader 的提示，还是照常往下发（可能已经在升级模式了）')

        #开始包：4字节文件大小 + 4字节CRC32
        start_data = struct.pack('<II', total, crc)
        started = False

        for _ in range(3):
            ser.write(build_frame(CMD_START, 0, start_data))
            ser.flush()
            print('发送开始包，板子正在擦除，请稍等 ...')

            reply = wait_reply(ser, 30)
            if reply is None:
                print('没收到回复，重发开始包')
                continue

            status, _ = reply
            if status == REPLY_OK:
                started = True
                break

            print('板子拒绝了开始包，状态 0x%02X' % status)
            return 1

        if not started:
            print('开始包一直没有成功')
            return 1

        #数据包：按包号发，收到ACK就往前，收到RETRY就按板子说的包号重发
        seq = 0
        retry = 0
        start_time = time.time()

        while seq * PACKET_SIZE < total:
            offset = seq * PACKET_SIZE
            chunk = firmware[offset:offset + PACKET_SIZE]
            frame = build_frame(CMD_DATA, seq, chunk)

            reply = None
            for _ in range(5):
                ser.write(frame)
                ser.flush()
                reply = wait_reply(ser, 5)
                if reply is not None:
                    break

            if reply is None:
                print('\n第 %d 包没有回复' % seq)
                return 1

            status, expect = reply

            if status == REPLY_OK:
                seq = expect
                retry = 0
                done = min(seq * PACKET_SIZE, total)
                if VERBOSE:
                    if (seq % 64) == 0:
                        print('发送中 %d/%d (%.1f%%)' %
                              (done, total, done * 100.0 / total), flush=True)
                else:
                    print('\r发送中 %d/%d (%.1f%%)' % (done, total, done * 100.0 / total),
                          end='', flush=True)
            elif status == REPLY_RETRY:
                seq = expect
                retry += 1
                if retry > 20:
                    print('\n重试次数太多了，停下来')
                    return 1
            else:
                print('\nbootloader 报错，状态 0x%02X' % status)
                return 1

        print('')

        #结束包：数据是空的，板子自己核对整个文件的CRC
        reply = None
        for _ in range(5):
            ser.write(build_frame(CMD_END, seq, b''))
            ser.flush()
            reply = wait_reply(ser, 5)
            if reply is not None:
                break

        if reply is None:
            print('结束包没有回复')
            return 1

        status, _ = reply
        if status != REPLY_OK:
            print('CRC 校验没通过，状态 0x%02X' % status)
            return 1

        cost = time.time() - start_time
        print('升级成功，用了 %.1f 秒，平均 %.1f KB/s' % (cost, total / 1024.0 / cost))
        return 0


if __name__ == '__main__':
    sys.exit(main())
