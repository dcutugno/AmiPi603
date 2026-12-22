/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.

    QPU encoding/conventions adapted from Mesa qpu_pack.c, qpu_instr.h,
    v3d_nir_lower_io.c, nir_to_vir.c, v3d_tex.c and qpu_schedule.c at
    5719eb72fdfa70add61954c51e066b7d3642c729. Vertex VPM flow cross-checked
    against Random06457 gl_rainbow_triangle.cpp at
    a4f74ff75963cf387fe5a42b6c6aeb2d67923c5f; hand-assembled, not copied binaries.

    Copyright © 2010 Intel Corporation
    Copyright © 2014-2017 Broadcom
    Copyright © 2015 Broadcom
    Copyright © 2016 Broadcom
    Copyright © 2016-2018 Broadcom
    Copyright © 2021 Raspberry Pi Ltd
    Copyright (c) 2022 Random06457

    Permission is hereby granted, free of charge, to any person obtaining a
    copy of this software and associated documentation files (the "Software"),
    to deal in the Software without restriction, including without limitation
    the rights to use, copy, modify, merge, publish, distribute, sublicense,
    and/or sell copies of the Software, and to permit persons to whom the
    Software is furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice (including the next
    paragraph) shall be included in all copies or substantial portions of the
    Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
    THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
    FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
    IN THE SOFTWARE.
*/

#pragma once
#include <stdint.h>
// Generated QPU blocks. Runtime only concatenates whole preassembled instructions.
#define V3D_MT_VS 0u
#define V3D_MT_VS_FACTOR0 1u
#define V3D_MT_VS_FACTOR1 2u
#define V3D_MT_VS_FACTOR2 3u
#define V3D_MT_HEAD0 4u
#define V3D_MT_HEAD1 5u
#define V3D_MT_HEAD_FACTOR0 6u
#define V3D_MT_HEAD_FACTOR1 7u
#define V3D_MT_HEAD_FACTOR2 8u
#define V3D_MT_FOG_FACTOR 9u
#define V3D_MT_FACTOR 10u
#define V3D_MT_ARG_0_0_0 11u
#define V3D_MT_ARG_0_0_1 12u
#define V3D_MT_ARG_0_0_2 13u
#define V3D_MT_ARG_0_1_0 14u
#define V3D_MT_ARG_0_1_1 15u
#define V3D_MT_ARG_0_1_2 16u
#define V3D_MT_ARG_0_2_0 17u
#define V3D_MT_ARG_0_2_1 18u
#define V3D_MT_ARG_0_2_2 19u
#define V3D_MT_ARG_0_3_0 20u
#define V3D_MT_ARG_0_3_1 21u
#define V3D_MT_ARG_0_3_2 22u
#define V3D_MT_ARG_1_0_0 23u
#define V3D_MT_ARG_1_0_1 24u
#define V3D_MT_ARG_1_0_2 25u
#define V3D_MT_ARG_1_1_0 26u
#define V3D_MT_ARG_1_1_1 27u
#define V3D_MT_ARG_1_1_2 28u
#define V3D_MT_ARG_1_2_0 29u
#define V3D_MT_ARG_1_2_1 30u
#define V3D_MT_ARG_1_2_2 31u
#define V3D_MT_ARG_1_3_0 32u
#define V3D_MT_ARG_1_3_1 33u
#define V3D_MT_ARG_1_3_2 34u
#define V3D_MT_ARG_2_0_0 35u
#define V3D_MT_ARG_2_0_1 36u
#define V3D_MT_ARG_2_0_2 37u
#define V3D_MT_ARG_2_1_0 38u
#define V3D_MT_ARG_2_1_1 39u
#define V3D_MT_ARG_2_1_2 40u
#define V3D_MT_ARG_2_2_0 41u
#define V3D_MT_ARG_2_2_1 42u
#define V3D_MT_ARG_2_2_2 43u
#define V3D_MT_ARG_2_3_0 44u
#define V3D_MT_ARG_2_3_1 45u
#define V3D_MT_ARG_2_3_2 46u
#define V3D_MT_ARG_3_0_0 47u
#define V3D_MT_ARG_3_0_1 48u
#define V3D_MT_ARG_3_0_2 49u
#define V3D_MT_ARG_3_1_0 50u
#define V3D_MT_ARG_3_1_1 51u
#define V3D_MT_ARG_3_1_2 52u
#define V3D_MT_ARG_3_2_0 53u
#define V3D_MT_ARG_3_2_1 54u
#define V3D_MT_ARG_3_2_2 55u
#define V3D_MT_ARG_3_3_0 56u
#define V3D_MT_ARG_3_3_1 57u
#define V3D_MT_ARG_3_3_2 58u
#define V3D_MT_ARG_4_0_0 59u
#define V3D_MT_ARG_4_0_1 60u
#define V3D_MT_ARG_4_0_2 61u
#define V3D_MT_ARG_4_1_0 62u
#define V3D_MT_ARG_4_1_1 63u
#define V3D_MT_ARG_4_1_2 64u
#define V3D_MT_ARG_4_2_0 65u
#define V3D_MT_ARG_4_2_1 66u
#define V3D_MT_ARG_4_2_2 67u
#define V3D_MT_ARG_4_3_0 68u
#define V3D_MT_ARG_4_3_1 69u
#define V3D_MT_ARG_4_3_2 70u
#define V3D_MT_ARG_5_0_0 71u
#define V3D_MT_ARG_5_0_1 72u
#define V3D_MT_ARG_5_0_2 73u
#define V3D_MT_ARG_5_1_0 74u
#define V3D_MT_ARG_5_1_1 75u
#define V3D_MT_ARG_5_1_2 76u
#define V3D_MT_ARG_5_2_0 77u
#define V3D_MT_ARG_5_2_1 78u
#define V3D_MT_ARG_5_2_2 79u
#define V3D_MT_ARG_5_3_0 80u
#define V3D_MT_ARG_5_3_1 81u
#define V3D_MT_ARG_5_3_2 82u
#define V3D_MT_ARG_6_0_0 83u
#define V3D_MT_ARG_6_0_1 84u
#define V3D_MT_ARG_6_0_2 85u
#define V3D_MT_ARG_6_1_0 86u
#define V3D_MT_ARG_6_1_1 87u
#define V3D_MT_ARG_6_1_2 88u
#define V3D_MT_ARG_6_2_0 89u
#define V3D_MT_ARG_6_2_1 90u
#define V3D_MT_ARG_6_2_2 91u
#define V3D_MT_ARG_6_3_0 92u
#define V3D_MT_ARG_6_3_1 93u
#define V3D_MT_ARG_6_3_2 94u
#define V3D_MT_ARG_7_0_0 95u
#define V3D_MT_ARG_7_0_1 96u
#define V3D_MT_ARG_7_0_2 97u
#define V3D_MT_ARG_7_1_0 98u
#define V3D_MT_ARG_7_1_1 99u
#define V3D_MT_ARG_7_1_2 100u
#define V3D_MT_ARG_7_2_0 101u
#define V3D_MT_ARG_7_2_1 102u
#define V3D_MT_ARG_7_2_2 103u
#define V3D_MT_ARG_7_3_0 104u
#define V3D_MT_ARG_7_3_1 105u
#define V3D_MT_ARG_7_3_2 106u
#define V3D_MT_ARG_8_0_0 107u
#define V3D_MT_ARG_8_0_1 108u
#define V3D_MT_ARG_8_0_2 109u
#define V3D_MT_ARG_8_1_0 110u
#define V3D_MT_ARG_8_1_1 111u
#define V3D_MT_ARG_8_1_2 112u
#define V3D_MT_ARG_8_2_0 113u
#define V3D_MT_ARG_8_2_1 114u
#define V3D_MT_ARG_8_2_2 115u
#define V3D_MT_ARG_8_3_0 116u
#define V3D_MT_ARG_8_3_1 117u
#define V3D_MT_ARG_8_3_2 118u
#define V3D_MT_ARG_9_0_0 119u
#define V3D_MT_ARG_9_0_1 120u
#define V3D_MT_ARG_9_0_2 121u
#define V3D_MT_ARG_9_1_0 122u
#define V3D_MT_ARG_9_1_1 123u
#define V3D_MT_ARG_9_1_2 124u
#define V3D_MT_ARG_9_2_0 125u
#define V3D_MT_ARG_9_2_1 126u
#define V3D_MT_ARG_9_2_2 127u
#define V3D_MT_ARG_9_3_0 128u
#define V3D_MT_ARG_9_3_1 129u
#define V3D_MT_ARG_9_3_2 130u
#define V3D_MT_ARG_10_0_0 131u
#define V3D_MT_ARG_10_0_1 132u
#define V3D_MT_ARG_10_0_2 133u
#define V3D_MT_ARG_10_1_0 134u
#define V3D_MT_ARG_10_1_1 135u
#define V3D_MT_ARG_10_1_2 136u
#define V3D_MT_ARG_10_2_0 137u
#define V3D_MT_ARG_10_2_1 138u
#define V3D_MT_ARG_10_2_2 139u
#define V3D_MT_ARG_10_3_0 140u
#define V3D_MT_ARG_10_3_1 141u
#define V3D_MT_ARG_10_3_2 142u
#define V3D_MT_ARG_11_0_0 143u
#define V3D_MT_ARG_11_0_1 144u
#define V3D_MT_ARG_11_0_2 145u
#define V3D_MT_ARG_11_1_0 146u
#define V3D_MT_ARG_11_1_1 147u
#define V3D_MT_ARG_11_1_2 148u
#define V3D_MT_ARG_11_2_0 149u
#define V3D_MT_ARG_11_2_1 150u
#define V3D_MT_ARG_11_2_2 151u
#define V3D_MT_ARG_11_3_0 152u
#define V3D_MT_ARG_11_3_1 153u
#define V3D_MT_ARG_11_3_2 154u
#define V3D_MT_ARG_12_0_0 155u
#define V3D_MT_ARG_12_0_1 156u
#define V3D_MT_ARG_12_0_2 157u
#define V3D_MT_ARG_12_1_0 158u
#define V3D_MT_ARG_12_1_1 159u
#define V3D_MT_ARG_12_1_2 160u
#define V3D_MT_ARG_12_2_0 161u
#define V3D_MT_ARG_12_2_1 162u
#define V3D_MT_ARG_12_2_2 163u
#define V3D_MT_ARG_12_3_0 164u
#define V3D_MT_ARG_12_3_1 165u
#define V3D_MT_ARG_12_3_2 166u
#define V3D_MT_ARG_13_0_0 167u
#define V3D_MT_ARG_13_0_1 168u
#define V3D_MT_ARG_13_0_2 169u
#define V3D_MT_ARG_13_1_0 170u
#define V3D_MT_ARG_13_1_1 171u
#define V3D_MT_ARG_13_1_2 172u
#define V3D_MT_ARG_13_2_0 173u
#define V3D_MT_ARG_13_2_1 174u
#define V3D_MT_ARG_13_2_2 175u
#define V3D_MT_ARG_13_3_0 176u
#define V3D_MT_ARG_13_3_1 177u
#define V3D_MT_ARG_13_3_2 178u
#define V3D_MT_ARG_14_0_0 179u
#define V3D_MT_ARG_14_0_1 180u
#define V3D_MT_ARG_14_0_2 181u
#define V3D_MT_ARG_14_1_0 182u
#define V3D_MT_ARG_14_1_1 183u
#define V3D_MT_ARG_14_1_2 184u
#define V3D_MT_ARG_14_2_0 185u
#define V3D_MT_ARG_14_2_1 186u
#define V3D_MT_ARG_14_2_2 187u
#define V3D_MT_ARG_14_3_0 188u
#define V3D_MT_ARG_14_3_1 189u
#define V3D_MT_ARG_14_3_2 190u
#define V3D_MT_ARG_15_0_0 191u
#define V3D_MT_ARG_15_0_1 192u
#define V3D_MT_ARG_15_0_2 193u
#define V3D_MT_ARG_15_1_0 194u
#define V3D_MT_ARG_15_1_1 195u
#define V3D_MT_ARG_15_1_2 196u
#define V3D_MT_ARG_15_2_0 197u
#define V3D_MT_ARG_15_2_1 198u
#define V3D_MT_ARG_15_2_2 199u
#define V3D_MT_ARG_15_3_0 200u
#define V3D_MT_ARG_15_3_1 201u
#define V3D_MT_ARG_15_3_2 202u
#define V3D_MT_ARG_16_0_0 203u
#define V3D_MT_ARG_16_0_1 204u
#define V3D_MT_ARG_16_0_2 205u
#define V3D_MT_ARG_16_1_0 206u
#define V3D_MT_ARG_16_1_1 207u
#define V3D_MT_ARG_16_1_2 208u
#define V3D_MT_ARG_16_2_0 209u
#define V3D_MT_ARG_16_2_1 210u
#define V3D_MT_ARG_16_2_2 211u
#define V3D_MT_ARG_16_3_0 212u
#define V3D_MT_ARG_16_3_1 213u
#define V3D_MT_ARG_16_3_2 214u
#define V3D_MT_ARG_17_0_0 215u
#define V3D_MT_ARG_17_0_1 216u
#define V3D_MT_ARG_17_0_2 217u
#define V3D_MT_ARG_17_1_0 218u
#define V3D_MT_ARG_17_1_1 219u
#define V3D_MT_ARG_17_1_2 220u
#define V3D_MT_ARG_17_2_0 221u
#define V3D_MT_ARG_17_2_1 222u
#define V3D_MT_ARG_17_2_2 223u
#define V3D_MT_ARG_17_3_0 224u
#define V3D_MT_ARG_17_3_1 225u
#define V3D_MT_ARG_17_3_2 226u
#define V3D_MT_ARG_18_0_0 227u
#define V3D_MT_ARG_18_0_1 228u
#define V3D_MT_ARG_18_0_2 229u
#define V3D_MT_ARG_18_1_0 230u
#define V3D_MT_ARG_18_1_1 231u
#define V3D_MT_ARG_18_1_2 232u
#define V3D_MT_ARG_18_2_0 233u
#define V3D_MT_ARG_18_2_1 234u
#define V3D_MT_ARG_18_2_2 235u
#define V3D_MT_ARG_18_3_0 236u
#define V3D_MT_ARG_18_3_1 237u
#define V3D_MT_ARG_18_3_2 238u
#define V3D_MT_ARG_19_0_0 239u
#define V3D_MT_ARG_19_0_1 240u
#define V3D_MT_ARG_19_0_2 241u
#define V3D_MT_ARG_19_1_0 242u
#define V3D_MT_ARG_19_1_1 243u
#define V3D_MT_ARG_19_1_2 244u
#define V3D_MT_ARG_19_2_0 245u
#define V3D_MT_ARG_19_2_1 246u
#define V3D_MT_ARG_19_2_2 247u
#define V3D_MT_ARG_19_3_0 248u
#define V3D_MT_ARG_19_3_1 249u
#define V3D_MT_ARG_19_3_2 250u
#define V3D_MT_ARG_20_0_0 251u
#define V3D_MT_ARG_20_0_1 252u
#define V3D_MT_ARG_20_0_2 253u
#define V3D_MT_ARG_20_1_0 254u
#define V3D_MT_ARG_20_1_1 255u
#define V3D_MT_ARG_20_1_2 256u
#define V3D_MT_ARG_20_2_0 257u
#define V3D_MT_ARG_20_2_1 258u
#define V3D_MT_ARG_20_2_2 259u
#define V3D_MT_ARG_20_3_0 260u
#define V3D_MT_ARG_20_3_1 261u
#define V3D_MT_ARG_20_3_2 262u
#define V3D_MT_ARG_21_0_0 263u
#define V3D_MT_ARG_21_0_1 264u
#define V3D_MT_ARG_21_0_2 265u
#define V3D_MT_ARG_21_1_0 266u
#define V3D_MT_ARG_21_1_1 267u
#define V3D_MT_ARG_21_1_2 268u
#define V3D_MT_ARG_21_2_0 269u
#define V3D_MT_ARG_21_2_1 270u
#define V3D_MT_ARG_21_2_2 271u
#define V3D_MT_ARG_21_3_0 272u
#define V3D_MT_ARG_21_3_1 273u
#define V3D_MT_ARG_21_3_2 274u
#define V3D_MT_ARG_22_0_0 275u
#define V3D_MT_ARG_22_0_1 276u
#define V3D_MT_ARG_22_0_2 277u
#define V3D_MT_ARG_22_1_0 278u
#define V3D_MT_ARG_22_1_1 279u
#define V3D_MT_ARG_22_1_2 280u
#define V3D_MT_ARG_22_2_0 281u
#define V3D_MT_ARG_22_2_1 282u
#define V3D_MT_ARG_22_2_2 283u
#define V3D_MT_ARG_22_3_0 284u
#define V3D_MT_ARG_22_3_1 285u
#define V3D_MT_ARG_22_3_2 286u
#define V3D_MT_ARG_23_0_0 287u
#define V3D_MT_ARG_23_0_1 288u
#define V3D_MT_ARG_23_0_2 289u
#define V3D_MT_ARG_23_1_0 290u
#define V3D_MT_ARG_23_1_1 291u
#define V3D_MT_ARG_23_1_2 292u
#define V3D_MT_ARG_23_2_0 293u
#define V3D_MT_ARG_23_2_1 294u
#define V3D_MT_ARG_23_2_2 295u
#define V3D_MT_ARG_23_3_0 296u
#define V3D_MT_ARG_23_3_1 297u
#define V3D_MT_ARG_23_3_2 298u
#define V3D_MT_ARG_24_0_0 299u
#define V3D_MT_ARG_24_0_1 300u
#define V3D_MT_ARG_24_0_2 301u
#define V3D_MT_ARG_24_1_0 302u
#define V3D_MT_ARG_24_1_1 303u
#define V3D_MT_ARG_24_1_2 304u
#define V3D_MT_ARG_24_2_0 305u
#define V3D_MT_ARG_24_2_1 306u
#define V3D_MT_ARG_24_2_2 307u
#define V3D_MT_ARG_24_3_0 308u
#define V3D_MT_ARG_24_3_1 309u
#define V3D_MT_ARG_24_3_2 310u
#define V3D_MT_ARG_25_0_0 311u
#define V3D_MT_ARG_25_0_1 312u
#define V3D_MT_ARG_25_0_2 313u
#define V3D_MT_ARG_25_1_0 314u
#define V3D_MT_ARG_25_1_1 315u
#define V3D_MT_ARG_25_1_2 316u
#define V3D_MT_ARG_25_2_0 317u
#define V3D_MT_ARG_25_2_1 318u
#define V3D_MT_ARG_25_2_2 319u
#define V3D_MT_ARG_25_3_0 320u
#define V3D_MT_ARG_25_3_1 321u
#define V3D_MT_ARG_25_3_2 322u
#define V3D_MT_ARG_26_0_0 323u
#define V3D_MT_ARG_26_0_1 324u
#define V3D_MT_ARG_26_0_2 325u
#define V3D_MT_ARG_26_1_0 326u
#define V3D_MT_ARG_26_1_1 327u
#define V3D_MT_ARG_26_1_2 328u
#define V3D_MT_ARG_26_2_0 329u
#define V3D_MT_ARG_26_2_1 330u
#define V3D_MT_ARG_26_2_2 331u
#define V3D_MT_ARG_26_3_0 332u
#define V3D_MT_ARG_26_3_1 333u
#define V3D_MT_ARG_26_3_2 334u
#define V3D_MT_ARG_27_0_0 335u
#define V3D_MT_ARG_27_0_1 336u
#define V3D_MT_ARG_27_0_2 337u
#define V3D_MT_ARG_27_1_0 338u
#define V3D_MT_ARG_27_1_1 339u
#define V3D_MT_ARG_27_1_2 340u
#define V3D_MT_ARG_27_2_0 341u
#define V3D_MT_ARG_27_2_1 342u
#define V3D_MT_ARG_27_2_2 343u
#define V3D_MT_ARG_27_3_0 344u
#define V3D_MT_ARG_27_3_1 345u
#define V3D_MT_ARG_27_3_2 346u
#define V3D_MT_ARG_28_0_0 347u
#define V3D_MT_ARG_28_0_1 348u
#define V3D_MT_ARG_28_0_2 349u
#define V3D_MT_ARG_28_1_0 350u
#define V3D_MT_ARG_28_1_1 351u
#define V3D_MT_ARG_28_1_2 352u
#define V3D_MT_ARG_28_2_0 353u
#define V3D_MT_ARG_28_2_1 354u
#define V3D_MT_ARG_28_2_2 355u
#define V3D_MT_ARG_28_3_0 356u
#define V3D_MT_ARG_28_3_1 357u
#define V3D_MT_ARG_28_3_2 358u
#define V3D_MT_ARG_29_0_0 359u
#define V3D_MT_ARG_29_0_1 360u
#define V3D_MT_ARG_29_0_2 361u
#define V3D_MT_ARG_29_1_0 362u
#define V3D_MT_ARG_29_1_1 363u
#define V3D_MT_ARG_29_1_2 364u
#define V3D_MT_ARG_29_2_0 365u
#define V3D_MT_ARG_29_2_1 366u
#define V3D_MT_ARG_29_2_2 367u
#define V3D_MT_ARG_29_3_0 368u
#define V3D_MT_ARG_29_3_1 369u
#define V3D_MT_ARG_29_3_2 370u
#define V3D_MT_ARG_30_0_0 371u
#define V3D_MT_ARG_30_0_1 372u
#define V3D_MT_ARG_30_0_2 373u
#define V3D_MT_ARG_30_1_0 374u
#define V3D_MT_ARG_30_1_1 375u
#define V3D_MT_ARG_30_1_2 376u
#define V3D_MT_ARG_30_2_0 377u
#define V3D_MT_ARG_30_2_1 378u
#define V3D_MT_ARG_30_2_2 379u
#define V3D_MT_ARG_30_3_0 380u
#define V3D_MT_ARG_30_3_1 381u
#define V3D_MT_ARG_30_3_2 382u
#define V3D_MT_ARG_31_0_0 383u
#define V3D_MT_ARG_31_0_1 384u
#define V3D_MT_ARG_31_0_2 385u
#define V3D_MT_ARG_31_1_0 386u
#define V3D_MT_ARG_31_1_1 387u
#define V3D_MT_ARG_31_1_2 388u
#define V3D_MT_ARG_31_2_0 389u
#define V3D_MT_ARG_31_2_1 390u
#define V3D_MT_ARG_31_2_2 391u
#define V3D_MT_ARG_31_3_0 392u
#define V3D_MT_ARG_31_3_1 393u
#define V3D_MT_ARG_31_3_2 394u
#define V3D_MT_OP1 395u
#define V3D_MT_OP2 396u
#define V3D_MT_OP3 397u
#define V3D_MT_OP4 398u
#define V3D_MT_OP5 399u
#define V3D_MT_OP6 400u
#define V3D_MT_OP7 401u
#define V3D_MT_OP8 402u
#define V3D_MT_OP9 403u
#define V3D_MT_DOT_START 404u
#define V3D_MT_DOT_ADD 405u
#define V3D_MT_DOT_RESULT 406u
#define V3D_MT_SCALE1 407u
#define V3D_MT_SCALE2 408u
#define V3D_MT_SCALE4 409u
#define V3D_MT_OUT0 410u
#define V3D_MT_OUT1 411u
#define V3D_MT_OUT2 412u
#define V3D_MT_OUT3 413u
#define V3D_MT_FOG 414u
#define V3D_MT_TAIL 415u
#define V3D_MT_ALPHA 416u
struct V3dMtBlock { uint16_t offset, count; };
static const struct V3dMtBlock v3d_mt_blocks[] = {
    { 0, 47 },
    { 47, 36 },
    { 83, 38 },
    { 121, 49 },
    { 170, 48 },
    { 218, 77 },
    { 295, 34 },
    { 329, 51 },
    { 380, 80 },
    { 460, 14 },
    { 474, 8 },
    { 482, 2 },
    { 484, 2 },
    { 486, 2 },
    { 488, 2 },
    { 490, 2 },
    { 492, 2 },
    { 494, 2 },
    { 496, 2 },
    { 498, 2 },
    { 500, 2 },
    { 502, 2 },
    { 504, 2 },
    { 506, 2 },
    { 508, 2 },
    { 510, 2 },
    { 512, 2 },
    { 514, 2 },
    { 516, 2 },
    { 518, 2 },
    { 520, 2 },
    { 522, 2 },
    { 524, 2 },
    { 526, 2 },
    { 528, 2 },
    { 530, 2 },
    { 532, 2 },
    { 534, 2 },
    { 536, 2 },
    { 538, 2 },
    { 540, 2 },
    { 542, 2 },
    { 544, 2 },
    { 546, 2 },
    { 548, 2 },
    { 550, 2 },
    { 552, 2 },
    { 554, 2 },
    { 556, 2 },
    { 558, 2 },
    { 560, 2 },
    { 562, 2 },
    { 564, 2 },
    { 566, 2 },
    { 568, 2 },
    { 570, 2 },
    { 572, 2 },
    { 574, 2 },
    { 576, 2 },
    { 578, 2 },
    { 580, 2 },
    { 582, 2 },
    { 584, 2 },
    { 586, 2 },
    { 588, 2 },
    { 590, 2 },
    { 592, 2 },
    { 594, 2 },
    { 596, 2 },
    { 598, 2 },
    { 600, 2 },
    { 602, 1 },
    { 603, 1 },
    { 604, 1 },
    { 605, 1 },
    { 606, 1 },
    { 607, 1 },
    { 608, 1 },
    { 609, 1 },
    { 610, 1 },
    { 611, 1 },
    { 612, 1 },
    { 613, 1 },
    { 614, 1 },
    { 615, 1 },
    { 616, 1 },
    { 617, 1 },
    { 618, 1 },
    { 619, 1 },
    { 620, 1 },
    { 621, 1 },
    { 622, 1 },
    { 623, 1 },
    { 624, 1 },
    { 625, 1 },
    { 626, 1 },
    { 627, 1 },
    { 628, 1 },
    { 629, 1 },
    { 630, 1 },
    { 631, 1 },
    { 632, 1 },
    { 633, 1 },
    { 634, 1 },
    { 635, 1 },
    { 636, 1 },
    { 637, 1 },
    { 638, 2 },
    { 640, 2 },
    { 642, 2 },
    { 644, 2 },
    { 646, 2 },
    { 648, 2 },
    { 650, 2 },
    { 652, 2 },
    { 654, 2 },
    { 656, 2 },
    { 658, 2 },
    { 660, 2 },
    { 662, 2 },
    { 664, 2 },
    { 666, 2 },
    { 668, 2 },
    { 670, 2 },
    { 672, 2 },
    { 674, 2 },
    { 676, 2 },
    { 678, 2 },
    { 680, 2 },
    { 682, 2 },
    { 684, 2 },
    { 686, 2 },
    { 688, 2 },
    { 690, 2 },
    { 692, 2 },
    { 694, 2 },
    { 696, 2 },
    { 698, 2 },
    { 700, 2 },
    { 702, 2 },
    { 704, 2 },
    { 706, 2 },
    { 708, 2 },
    { 710, 2 },
    { 712, 2 },
    { 714, 2 },
    { 716, 2 },
    { 718, 2 },
    { 720, 2 },
    { 722, 2 },
    { 724, 2 },
    { 726, 2 },
    { 728, 2 },
    { 730, 2 },
    { 732, 2 },
    { 734, 2 },
    { 736, 2 },
    { 738, 2 },
    { 740, 2 },
    { 742, 2 },
    { 744, 2 },
    { 746, 2 },
    { 748, 2 },
    { 750, 2 },
    { 752, 2 },
    { 754, 2 },
    { 756, 2 },
    { 758, 1 },
    { 759, 1 },
    { 760, 1 },
    { 761, 1 },
    { 762, 1 },
    { 763, 1 },
    { 764, 1 },
    { 765, 1 },
    { 766, 1 },
    { 767, 1 },
    { 768, 1 },
    { 769, 1 },
    { 770, 1 },
    { 771, 1 },
    { 772, 1 },
    { 773, 1 },
    { 774, 1 },
    { 775, 1 },
    { 776, 1 },
    { 777, 1 },
    { 778, 1 },
    { 779, 1 },
    { 780, 1 },
    { 781, 1 },
    { 782, 1 },
    { 783, 1 },
    { 784, 1 },
    { 785, 1 },
    { 786, 1 },
    { 787, 1 },
    { 788, 1 },
    { 789, 1 },
    { 790, 1 },
    { 791, 1 },
    { 792, 1 },
    { 793, 1 },
    { 794, 4 },
    { 798, 4 },
    { 802, 4 },
    { 806, 4 },
    { 810, 4 },
    { 814, 4 },
    { 818, 4 },
    { 822, 4 },
    { 826, 4 },
    { 830, 4 },
    { 834, 4 },
    { 838, 4 },
    { 842, 4 },
    { 846, 4 },
    { 850, 4 },
    { 854, 4 },
    { 858, 4 },
    { 862, 4 },
    { 866, 4 },
    { 870, 4 },
    { 874, 4 },
    { 878, 4 },
    { 882, 4 },
    { 886, 4 },
    { 890, 4 },
    { 894, 4 },
    { 898, 4 },
    { 902, 4 },
    { 906, 4 },
    { 910, 4 },
    { 914, 4 },
    { 918, 4 },
    { 922, 4 },
    { 926, 4 },
    { 930, 4 },
    { 934, 4 },
    { 938, 4 },
    { 942, 4 },
    { 946, 4 },
    { 950, 4 },
    { 954, 4 },
    { 958, 4 },
    { 962, 4 },
    { 966, 4 },
    { 970, 4 },
    { 974, 4 },
    { 978, 4 },
    { 982, 4 },
    { 986, 4 },
    { 990, 4 },
    { 994, 4 },
    { 998, 4 },
    { 1002, 4 },
    { 1006, 4 },
    { 1010, 4 },
    { 1014, 4 },
    { 1018, 4 },
    { 1022, 4 },
    { 1026, 4 },
    { 1030, 4 },
    { 1034, 1 },
    { 1035, 1 },
    { 1036, 1 },
    { 1037, 1 },
    { 1038, 1 },
    { 1039, 1 },
    { 1040, 1 },
    { 1041, 1 },
    { 1042, 1 },
    { 1043, 1 },
    { 1044, 1 },
    { 1045, 1 },
    { 1046, 1 },
    { 1047, 1 },
    { 1048, 1 },
    { 1049, 1 },
    { 1050, 1 },
    { 1051, 1 },
    { 1052, 1 },
    { 1053, 1 },
    { 1054, 1 },
    { 1055, 1 },
    { 1056, 1 },
    { 1057, 1 },
    { 1058, 1 },
    { 1059, 1 },
    { 1060, 1 },
    { 1061, 1 },
    { 1062, 1 },
    { 1063, 1 },
    { 1064, 1 },
    { 1065, 1 },
    { 1066, 1 },
    { 1067, 1 },
    { 1068, 1 },
    { 1069, 1 },
    { 1070, 4 },
    { 1074, 4 },
    { 1078, 4 },
    { 1082, 4 },
    { 1086, 4 },
    { 1090, 4 },
    { 1094, 4 },
    { 1098, 4 },
    { 1102, 4 },
    { 1106, 4 },
    { 1110, 4 },
    { 1114, 4 },
    { 1118, 4 },
    { 1122, 4 },
    { 1126, 4 },
    { 1130, 4 },
    { 1134, 4 },
    { 1138, 4 },
    { 1142, 4 },
    { 1146, 4 },
    { 1150, 4 },
    { 1154, 4 },
    { 1158, 4 },
    { 1162, 4 },
    { 1166, 4 },
    { 1170, 4 },
    { 1174, 4 },
    { 1178, 4 },
    { 1182, 4 },
    { 1186, 4 },
    { 1190, 4 },
    { 1194, 4 },
    { 1198, 4 },
    { 1202, 4 },
    { 1206, 4 },
    { 1210, 4 },
    { 1214, 4 },
    { 1218, 4 },
    { 1222, 4 },
    { 1226, 4 },
    { 1230, 4 },
    { 1234, 4 },
    { 1238, 4 },
    { 1242, 4 },
    { 1246, 4 },
    { 1250, 4 },
    { 1254, 4 },
    { 1258, 4 },
    { 1262, 4 },
    { 1266, 4 },
    { 1270, 4 },
    { 1274, 4 },
    { 1278, 4 },
    { 1282, 4 },
    { 1286, 4 },
    { 1290, 4 },
    { 1294, 4 },
    { 1298, 4 },
    { 1302, 4 },
    { 1306, 4 },
    { 1310, 1 },
    { 1311, 1 },
    { 1312, 1 },
    { 1313, 1 },
    { 1314, 1 },
    { 1315, 1 },
    { 1316, 1 },
    { 1317, 1 },
    { 1318, 1 },
    { 1319, 1 },
    { 1320, 1 },
    { 1321, 1 },
    { 1322, 1 },
    { 1323, 1 },
    { 1324, 1 },
    { 1325, 1 },
    { 1326, 1 },
    { 1327, 1 },
    { 1328, 1 },
    { 1329, 1 },
    { 1330, 1 },
    { 1331, 1 },
    { 1332, 1 },
    { 1333, 1 },
    { 1334, 1 },
    { 1335, 1 },
    { 1336, 1 },
    { 1337, 1 },
    { 1338, 1 },
    { 1339, 1 },
    { 1340, 1 },
    { 1341, 1 },
    { 1342, 1 },
    { 1343, 1 },
    { 1344, 1 },
    { 1345, 1 },
    { 1346, 1 },
    { 1347, 1 },
    { 1348, 1 },
    { 1349, 1 },
    { 1350, 1 },
    { 1351, 1 },
    { 1352, 2 },
    { 1354, 4 },
    { 1358, 2 },
    { 1360, 2 },
    { 1362, 4 },
    { 1366, 1 },
    { 1367, 2 },
    { 1369, 3 },
    { 1372, 4 },
    { 1376, 2 },
    { 1378, 2 },
    { 1380, 2 },
    { 1382, 2 },
    { 1384, 37 },
    { 1421, 5 },
    { 1426, 21 },
};
static const uint64_t v3d_mt_words[] = {
    UINT64_C(0x39c02184bc03f000), // ldvpmv_in rf4, 0; nop
    UINT64_C(0x39c02185bc03f040), // ldvpmv_in rf5, 1; nop
    UINT64_C(0x39c02186bc03f080), // ldvpmv_in rf6, 2; nop
    UINT64_C(0x39c02187bc03f0c0), // ldvpmv_in rf7, 3; nop
    UINT64_C(0x39c02188bc03f100), // ldvpmv_in rf8, 4; nop
    UINT64_C(0x39c02189bc03f140), // ldvpmv_in rf9, 5; nop
    UINT64_C(0x39c0218abc03f180), // ldvpmv_in rf10, 6; nop
    UINT64_C(0x39c0218bbc03f1c0), // ldvpmv_in rf11, 7; nop
    UINT64_C(0x39c0218cbc03f200), // ldvpmv_in rf12, 8; nop
    UINT64_C(0x39c0218dbc03f240), // ldvpmv_in rf13, 9; nop
    UINT64_C(0x39c0218ebc03f280), // ldvpmv_in rf14, 10; nop
    UINT64_C(0x39c0218fbc03f2c0), // ldvpmv_in rf15, 11; nop
    UINT64_C(0x39c02190bc03f300), // ldvpmv_in rf16, 12; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021940503f004), // fadd rf20, r5, rf4; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021950503f005), // fadd rf21, r5, rf5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x54001806bb500000), // nop; fmul r0, rf20, r5
    UINT64_C(0x380021a1f503f807), // ftoin r1, r0; nop
    UINT64_C(0x39c02180be03f021), // stvpmv 0, r1; nop
    UINT64_C(0x54001806bb540000), // nop; fmul r0, rf21, r5
    UINT64_C(0x380021a1f503f807), // ftoin r1, r0; nop
    UINT64_C(0x39c02180be03f061), // stvpmv 1, r1; nop
    UINT64_C(0x39c02180be03f086), // stvpmv 2, rf6; nop
    UINT64_C(0x39c02180be03f0c7), // stvpmv 3, rf7; nop
    UINT64_C(0x39c02180be03f108), // stvpmv 4, rf8; nop
    UINT64_C(0x39c02180be03f149), // stvpmv 5, rf9; nop
    UINT64_C(0x39c02180be03f18a), // stvpmv 6, rf10; nop
    UINT64_C(0x39c02180be03f1cb), // stvpmv 7, rf11; nop
    UINT64_C(0x39c02180be03f20c), // stvpmv 8, rf12; nop
    UINT64_C(0x39c02180be03f24d), // stvpmv 9, rf13; nop
    UINT64_C(0x38002192bc03f1e0), // recip rf18, rf7; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x540014c6bb412000), // nop; fmul rf19, rf16, rf18
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x54001806bb393000), // nop; fmul r0, rf14, rf19
    UINT64_C(0x39c02180be03f2a0), // stvpmv 10, r0; nop
    UINT64_C(0x54001806bb3d3000), // nop; fmul r0, rf15, rf19
    UINT64_C(0x39c02180be03f2e0), // stvpmv 11, r0; nop
    UINT64_C(0x39c02180be03f313), // stvpmv 12, rf19; nop
    UINT64_C(0x38003186bb03f010), // vpmwt -; nop
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x39c02184bc03f000), // ldvpmv_in rf4, 0; nop
    UINT64_C(0x39c02185bc03f040), // ldvpmv_in rf5, 1; nop
    UINT64_C(0x39c02186bc03f080), // ldvpmv_in rf6, 2; nop
    UINT64_C(0x39c02187bc03f0c0), // ldvpmv_in rf7, 3; nop
    UINT64_C(0x39c02188bc03f100), // ldvpmv_in rf8, 4; nop
    UINT64_C(0x39c02189bc03f140), // ldvpmv_in rf9, 5; nop
    UINT64_C(0x39c0218abc03f180), // ldvpmv_in rf10, 6; nop
    UINT64_C(0x39c0218bbc03f1c0), // ldvpmv_in rf11, 7; nop
    UINT64_C(0x39c0218cbc03f200), // ldvpmv_in rf12, 8; nop
    UINT64_C(0x39c0218dbc03f240), // ldvpmv_in rf13, 9; nop
    UINT64_C(0x39c0218ebc03f280), // ldvpmv_in rf14, 10; nop
    UINT64_C(0x39c0218fbc03f2c0), // ldvpmv_in rf15, 11; nop
    UINT64_C(0x39c02190bc03f300), // ldvpmv_in rf16, 12; nop
    UINT64_C(0x39c02191bc03f340), // ldvpmv_in rf17, 13; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021940503f004), // fadd rf20, r5, rf4; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021950503f005), // fadd rf21, r5, rf5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x54001806bb500000), // nop; fmul r0, rf20, r5
    UINT64_C(0x380021a1f503f807), // ftoin r1, r0; nop
    UINT64_C(0x39c02180be03f021), // stvpmv 0, r1; nop
    UINT64_C(0x54001806bb540000), // nop; fmul r0, rf21, r5
    UINT64_C(0x380021a1f503f807), // ftoin r1, r0; nop
    UINT64_C(0x39c02180be03f061), // stvpmv 1, r1; nop
    UINT64_C(0x39c02180be03f086), // stvpmv 2, rf6; nop
    UINT64_C(0x39c02180be03f0c7), // stvpmv 3, rf7; nop
    UINT64_C(0x39c02180be03f108), // stvpmv 4, rf8; nop
    UINT64_C(0x39c02180be03f149), // stvpmv 5, rf9; nop
    UINT64_C(0x39c02180be03f18a), // stvpmv 6, rf10; nop
    UINT64_C(0x39c02180be03f1cb), // stvpmv 7, rf11; nop
    UINT64_C(0x39c02180be03f211), // stvpmv 8, rf17; nop
    UINT64_C(0x38003186bb03f010), // vpmwt -; nop
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x39c02184bc03f000), // ldvpmv_in rf4, 0; nop
    UINT64_C(0x39c02185bc03f040), // ldvpmv_in rf5, 1; nop
    UINT64_C(0x39c02186bc03f080), // ldvpmv_in rf6, 2; nop
    UINT64_C(0x39c02187bc03f0c0), // ldvpmv_in rf7, 3; nop
    UINT64_C(0x39c02188bc03f100), // ldvpmv_in rf8, 4; nop
    UINT64_C(0x39c02189bc03f140), // ldvpmv_in rf9, 5; nop
    UINT64_C(0x39c0218abc03f180), // ldvpmv_in rf10, 6; nop
    UINT64_C(0x39c0218bbc03f1c0), // ldvpmv_in rf11, 7; nop
    UINT64_C(0x39c0218cbc03f200), // ldvpmv_in rf12, 8; nop
    UINT64_C(0x39c0218dbc03f240), // ldvpmv_in rf13, 9; nop
    UINT64_C(0x39c0218ebc03f280), // ldvpmv_in rf14, 10; nop
    UINT64_C(0x39c0218fbc03f2c0), // ldvpmv_in rf15, 11; nop
    UINT64_C(0x39c02190bc03f300), // ldvpmv_in rf16, 12; nop
    UINT64_C(0x39c02191bc03f340), // ldvpmv_in rf17, 13; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021940503f004), // fadd rf20, r5, rf4; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021950503f005), // fadd rf21, r5, rf5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x54001806bb500000), // nop; fmul r0, rf20, r5
    UINT64_C(0x380021a1f503f807), // ftoin r1, r0; nop
    UINT64_C(0x39c02180be03f021), // stvpmv 0, r1; nop
    UINT64_C(0x54001806bb540000), // nop; fmul r0, rf21, r5
    UINT64_C(0x380021a1f503f807), // ftoin r1, r0; nop
    UINT64_C(0x39c02180be03f061), // stvpmv 1, r1; nop
    UINT64_C(0x39c02180be03f086), // stvpmv 2, rf6; nop
    UINT64_C(0x39c02180be03f0c7), // stvpmv 3, rf7; nop
    UINT64_C(0x39c02180be03f108), // stvpmv 4, rf8; nop
    UINT64_C(0x39c02180be03f149), // stvpmv 5, rf9; nop
    UINT64_C(0x39c02180be03f18a), // stvpmv 6, rf10; nop
    UINT64_C(0x39c02180be03f1cb), // stvpmv 7, rf11; nop
    UINT64_C(0x39c02180be03f20c), // stvpmv 8, rf12; nop
    UINT64_C(0x39c02180be03f24d), // stvpmv 9, rf13; nop
    UINT64_C(0x39c02180be03f291), // stvpmv 10, rf17; nop
    UINT64_C(0x38003186bb03f010), // vpmwt -; nop
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x39c02184bc03f000), // ldvpmv_in rf4, 0; nop
    UINT64_C(0x39c02185bc03f040), // ldvpmv_in rf5, 1; nop
    UINT64_C(0x39c02186bc03f080), // ldvpmv_in rf6, 2; nop
    UINT64_C(0x39c02187bc03f0c0), // ldvpmv_in rf7, 3; nop
    UINT64_C(0x39c02188bc03f100), // ldvpmv_in rf8, 4; nop
    UINT64_C(0x39c02189bc03f140), // ldvpmv_in rf9, 5; nop
    UINT64_C(0x39c0218abc03f180), // ldvpmv_in rf10, 6; nop
    UINT64_C(0x39c0218bbc03f1c0), // ldvpmv_in rf11, 7; nop
    UINT64_C(0x39c0218cbc03f200), // ldvpmv_in rf12, 8; nop
    UINT64_C(0x39c0218dbc03f240), // ldvpmv_in rf13, 9; nop
    UINT64_C(0x39c0218ebc03f280), // ldvpmv_in rf14, 10; nop
    UINT64_C(0x39c0218fbc03f2c0), // ldvpmv_in rf15, 11; nop
    UINT64_C(0x39c02190bc03f300), // ldvpmv_in rf16, 12; nop
    UINT64_C(0x39c02191bc03f340), // ldvpmv_in rf17, 13; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021940503f004), // fadd rf20, r5, rf4; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021950503f005), // fadd rf21, r5, rf5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x54001806bb500000), // nop; fmul r0, rf20, r5
    UINT64_C(0x380021a1f503f807), // ftoin r1, r0; nop
    UINT64_C(0x39c02180be03f021), // stvpmv 0, r1; nop
    UINT64_C(0x54001806bb540000), // nop; fmul r0, rf21, r5
    UINT64_C(0x380021a1f503f807), // ftoin r1, r0; nop
    UINT64_C(0x39c02180be03f061), // stvpmv 1, r1; nop
    UINT64_C(0x39c02180be03f086), // stvpmv 2, rf6; nop
    UINT64_C(0x39c02180be03f0c7), // stvpmv 3, rf7; nop
    UINT64_C(0x39c02180be03f108), // stvpmv 4, rf8; nop
    UINT64_C(0x39c02180be03f149), // stvpmv 5, rf9; nop
    UINT64_C(0x39c02180be03f18a), // stvpmv 6, rf10; nop
    UINT64_C(0x39c02180be03f1cb), // stvpmv 7, rf11; nop
    UINT64_C(0x39c02180be03f20c), // stvpmv 8, rf12; nop
    UINT64_C(0x39c02180be03f24d), // stvpmv 9, rf13; nop
    UINT64_C(0x38002192bc03f1e0), // recip rf18, rf7; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x540014c6bb412000), // nop; fmul rf19, rf16, rf18
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x54001806bb393000), // nop; fmul r0, rf14, rf19
    UINT64_C(0x39c02180be03f2a0), // stvpmv 10, r0; nop
    UINT64_C(0x54001806bb3d3000), // nop; fmul r0, rf15, rf19
    UINT64_C(0x39c02180be03f2e0), // stvpmv 11, r0; nop
    UINT64_C(0x39c02180be03f313), // stvpmv 12, rf19; nop
    UINT64_C(0x39c02180be03f351), // stvpmv 13, rf17; nop
    UINT64_C(0x38003186bb03f010), // vpmwt -; nop
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001786bb0c3000), // nop; mov rf30, rf0
    UINT64_C(0x3800219fbc03f0e0), // recip rf31, rf0; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x39e071863c03f000), // sub.pushz -, r5, 0; nop
    UINT64_C(0x380015c6bb0c3000), // nop; mov rf23, rf0
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001706bb003000), // nop; mov rf28, r5
    UINT64_C(0x38082197b603f000), // or.ifa rf23, r5, r5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001746bb003000), // nop; mov rf29, r5
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x380021880503f021), // fadd rf8, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x380021890503f021), // fadd rf9, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800218a0503f021), // fadd rf10, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800218b0503f021), // fadd rf11, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb817000), // nop; fmul r1, r0, rf23
    UINT64_C(0x3800218c0503f021), // fadd rf12, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb817000), // nop; fmul r1, r0, rf23
    UINT64_C(0x3800218d0503f021), // fadd rf13, r1, r5; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001106bb203000), // nop; mov rf4, rf8
    UINT64_C(0x38001146bb243000), // nop; mov rf5, rf9
    UINT64_C(0x38001186bb283000), // nop; mov rf6, rf10
    UINT64_C(0x380011c6bb2c3000), // nop; mov rf7, rf11
    UINT64_C(0x38003886bb343000), // nop; mov tmut, rf13
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x38003846bb303000), // nop; mov tmus, rf12
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38847186bb03f000), // nop; nop; ldtmu.rf17
    UINT64_C(0x3884b186bb03f000), // nop; nop; ldtmu.rf18
    UINT64_C(0x64001306bb45c000), // nop; fmul rf12, rf17.l, rf28
    UINT64_C(0x74001346bb45c000), // nop; fmul rf13, rf17.h, rf28
    UINT64_C(0x64001386bb49c000), // nop; fmul rf14, rf18.l, rf28
    UINT64_C(0x740013c6bb49c000), // nop; fmul rf15, rf18.h, rf28
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001786bb0c3000), // nop; mov rf30, rf0
    UINT64_C(0x3800219fbc03f0e0), // recip rf31, rf0; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x39e071863c03f000), // sub.pushz -, r5, 0; nop
    UINT64_C(0x380015c6bb0c3000), // nop; mov rf23, rf0
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001706bb003000), // nop; mov rf28, r5
    UINT64_C(0x38082197b603f000), // or.ifa rf23, r5, r5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001746bb003000), // nop; mov rf29, r5
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x380021880503f021), // fadd rf8, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x380021890503f021), // fadd rf9, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800218a0503f021), // fadd rf10, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800218b0503f021), // fadd rf11, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb817000), // nop; fmul r1, r0, rf23
    UINT64_C(0x3800218c0503f021), // fadd rf12, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb817000), // nop; fmul r1, r0, rf23
    UINT64_C(0x3800218d0503f021), // fadd rf13, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb803000), // nop; fmul r1, r0, rf0
    UINT64_C(0x3800218e0503f021), // fadd rf14, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb803000), // nop; fmul r1, r0, rf0
    UINT64_C(0x3800218f0503f021), // fadd rf15, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb803000), // nop; fmul r1, r0, rf0
    UINT64_C(0x380021900503f021), // fadd rf16, r1, r5; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001106bb203000), // nop; mov rf4, rf8
    UINT64_C(0x38001146bb243000), // nop; mov rf5, rf9
    UINT64_C(0x38001186bb283000), // nop; mov rf6, rf10
    UINT64_C(0x380011c6bb2c3000), // nop; mov rf7, rf11
    UINT64_C(0x38001606bb383000), // nop; mov rf24, rf14
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38001686bb403000), // nop; mov rf26, rf16
    UINT64_C(0x38003886bb343000), // nop; mov tmut, rf13
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x38003846bb303000), // nop; mov tmus, rf12
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38847186bb03f000), // nop; nop; ldtmu.rf17
    UINT64_C(0x3884b186bb03f000), // nop; nop; ldtmu.rf18
    UINT64_C(0x64001306bb45c000), // nop; fmul rf12, rf17.l, rf28
    UINT64_C(0x74001346bb45c000), // nop; fmul rf13, rf17.h, rf28
    UINT64_C(0x64001386bb49c000), // nop; fmul rf14, rf18.l, rf28
    UINT64_C(0x740013c6bb49c000), // nop; fmul rf15, rf18.h, rf28
    UINT64_C(0x3800219bbc03f6a0), // recip rf27, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x54003886bb65b000), // nop; fmul tmut, rf25, rf27
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x54003846bb61b000), // nop; fmul tmus, rf24, rf27
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38863186bb03f000), // nop; nop; ldtmu.rf24
    UINT64_C(0x38867186bb03f000), // nop; nop; ldtmu.rf25
    UINT64_C(0x64001406bb61c000), // nop; fmul rf16, rf24.l, rf28
    UINT64_C(0x74001446bb61c000), // nop; fmul rf17, rf24.h, rf28
    UINT64_C(0x64001486bb65c000), // nop; fmul rf18, rf25.l, rf28
    UINT64_C(0x740014c6bb65c000), // nop; fmul rf19, rf25.h, rf28
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001786bb0c3000), // nop; mov rf30, rf0
    UINT64_C(0x3800219fbc03f0e0), // recip rf31, rf0; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x39e071863c03f000), // sub.pushz -, r5, 0; nop
    UINT64_C(0x380015c6bb0c3000), // nop; mov rf23, rf0
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001706bb003000), // nop; mov rf28, r5
    UINT64_C(0x38082197b603f000), // or.ifa rf23, r5, r5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001746bb003000), // nop; mov rf29, r5
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x380021880503f021), // fadd rf8, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x380021890503f021), // fadd rf9, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800218a0503f021), // fadd rf10, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800218b0503f021), // fadd rf11, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800219f0503f021), // fadd rf31, r1, r5; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001106bb203000), // nop; mov rf4, rf8
    UINT64_C(0x38001146bb243000), // nop; mov rf5, rf9
    UINT64_C(0x38001186bb283000), // nop; mov rf6, rf10
    UINT64_C(0x380011c6bb2c3000), // nop; mov rf7, rf11
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001786bb0c3000), // nop; mov rf30, rf0
    UINT64_C(0x3800219fbc03f0e0), // recip rf31, rf0; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x39e071863c03f000), // sub.pushz -, r5, 0; nop
    UINT64_C(0x380015c6bb0c3000), // nop; mov rf23, rf0
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001706bb003000), // nop; mov rf28, r5
    UINT64_C(0x38082197b603f000), // or.ifa rf23, r5, r5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001746bb003000), // nop; mov rf29, r5
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x380021880503f021), // fadd rf8, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x380021890503f021), // fadd rf9, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800218a0503f021), // fadd rf10, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800218b0503f021), // fadd rf11, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb817000), // nop; fmul r1, r0, rf23
    UINT64_C(0x3800218c0503f021), // fadd rf12, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb817000), // nop; fmul r1, r0, rf23
    UINT64_C(0x3800218d0503f021), // fadd rf13, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800219f0503f021), // fadd rf31, r1, r5; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001106bb203000), // nop; mov rf4, rf8
    UINT64_C(0x38001146bb243000), // nop; mov rf5, rf9
    UINT64_C(0x38001186bb283000), // nop; mov rf6, rf10
    UINT64_C(0x380011c6bb2c3000), // nop; mov rf7, rf11
    UINT64_C(0x38003886bb343000), // nop; mov tmut, rf13
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x38003846bb303000), // nop; mov tmus, rf12
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38847186bb03f000), // nop; nop; ldtmu.rf17
    UINT64_C(0x3884b186bb03f000), // nop; nop; ldtmu.rf18
    UINT64_C(0x64001306bb45c000), // nop; fmul rf12, rf17.l, rf28
    UINT64_C(0x74001346bb45c000), // nop; fmul rf13, rf17.h, rf28
    UINT64_C(0x64001386bb49c000), // nop; fmul rf14, rf18.l, rf28
    UINT64_C(0x740013c6bb49c000), // nop; fmul rf15, rf18.h, rf28
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001786bb0c3000), // nop; mov rf30, rf0
    UINT64_C(0x3800219fbc03f0e0), // recip rf31, rf0; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x39e071863c03f000), // sub.pushz -, r5, 0; nop
    UINT64_C(0x380015c6bb0c3000), // nop; mov rf23, rf0
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001706bb003000), // nop; mov rf28, r5
    UINT64_C(0x38082197b603f000), // or.ifa rf23, r5, r5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001746bb003000), // nop; mov rf29, r5
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x380021880503f021), // fadd rf8, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x380021890503f021), // fadd rf9, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800218a0503f021), // fadd rf10, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800218b0503f021), // fadd rf11, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb817000), // nop; fmul r1, r0, rf23
    UINT64_C(0x3800218c0503f021), // fadd rf12, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb817000), // nop; fmul r1, r0, rf23
    UINT64_C(0x3800218d0503f021), // fadd rf13, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb803000), // nop; fmul r1, r0, rf0
    UINT64_C(0x3800218e0503f021), // fadd rf14, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb803000), // nop; fmul r1, r0, rf0
    UINT64_C(0x3800218f0503f021), // fadd rf15, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x54001846bb803000), // nop; fmul r1, r0, rf0
    UINT64_C(0x380021900503f021), // fadd rf16, r1, r5; nop
    UINT64_C(0x39083186bb03f000), // nop; nop; ldvary.r0
    UINT64_C(0x38001846bb803000), // nop; mov r1, r0
    UINT64_C(0x3800219f0503f021), // fadd rf31, r1, r5; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001106bb203000), // nop; mov rf4, rf8
    UINT64_C(0x38001146bb243000), // nop; mov rf5, rf9
    UINT64_C(0x38001186bb283000), // nop; mov rf6, rf10
    UINT64_C(0x380011c6bb2c3000), // nop; mov rf7, rf11
    UINT64_C(0x38001606bb383000), // nop; mov rf24, rf14
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38001686bb403000), // nop; mov rf26, rf16
    UINT64_C(0x38003886bb343000), // nop; mov tmut, rf13
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x38003846bb303000), // nop; mov tmus, rf12
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38847186bb03f000), // nop; nop; ldtmu.rf17
    UINT64_C(0x3884b186bb03f000), // nop; nop; ldtmu.rf18
    UINT64_C(0x64001306bb45c000), // nop; fmul rf12, rf17.l, rf28
    UINT64_C(0x74001346bb45c000), // nop; fmul rf13, rf17.h, rf28
    UINT64_C(0x64001386bb49c000), // nop; fmul rf14, rf18.l, rf28
    UINT64_C(0x740013c6bb49c000), // nop; fmul rf15, rf18.h, rf28
    UINT64_C(0x3800219bbc03f6a0), // recip rf27, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x54003886bb65b000), // nop; fmul tmut, rf25, rf27
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x3a403186bb03f000), // nop; nop; wrtmuc
    UINT64_C(0x54003846bb61b000), // nop; fmul tmus, rf24, rf27
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38863186bb03f000), // nop; nop; ldtmu.rf24
    UINT64_C(0x38867186bb03f000), // nop; nop; ldtmu.rf25
    UINT64_C(0x64001406bb61c000), // nop; fmul rf16, rf24.l, rf28
    UINT64_C(0x74001446bb61c000), // nop; fmul rf17, rf24.h, rf28
    UINT64_C(0x64001486bb65c000), // nop; fmul rf18, rf25.l, rf28
    UINT64_C(0x740014c6bb65c000), // nop; fmul rf19, rf25.h, rf28
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x39c021a08503f01f), // fmax r0, 0, rf31; nop
    UINT64_C(0x3800219b8503f720), // fmin rf27, r0, rf28; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021a04503f200), // fsub r0, rf8, r5; nop
    UINT64_C(0x54001846bb81b000), // nop; fmul r1, r0, rf27
    UINT64_C(0x380021880503f021), // fadd rf8, r1, r5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021a04503f240), // fsub r0, rf9, r5; nop
    UINT64_C(0x54001846bb81b000), // nop; fmul r1, r0, rf27
    UINT64_C(0x380021890503f021), // fadd rf9, r1, r5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021a04503f280), // fsub r0, rf10, r5; nop
    UINT64_C(0x54001846bb81b000), // nop; fmul r1, r0, rf27
    UINT64_C(0x3800218a0503f021), // fadd rf10, r1, r5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001506bb003000), // nop; mov rf20, r5
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001546bb003000), // nop; mov rf21, r5
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001586bb003000), // nop; mov rf22, r5
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380015c6bb003000), // nop; mov rf23, r5
    UINT64_C(0x38001606bb203000), // nop; mov rf24, rf8
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb203000), // nop; mov rf25, rf8
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb203000), // nop; mov rf26, rf8
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb243000), // nop; mov rf24, rf9
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb243000), // nop; mov rf25, rf9
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb243000), // nop; mov rf26, rf9
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb283000), // nop; mov rf24, rf10
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb283000), // nop; mov rf25, rf10
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb283000), // nop; mov rf26, rf10
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb2c3000), // nop; mov rf24, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb2c3000), // nop; mov rf25, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb2c3000), // nop; mov rf26, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb103000), // nop; mov rf24, rf4
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb103000), // nop; mov rf25, rf4
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb103000), // nop; mov rf26, rf4
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb143000), // nop; mov rf24, rf5
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb143000), // nop; mov rf25, rf5
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb143000), // nop; mov rf26, rf5
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb183000), // nop; mov rf24, rf6
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb183000), // nop; mov rf25, rf6
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb183000), // nop; mov rf26, rf6
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb1c3000), // nop; mov rf24, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb1c3000), // nop; mov rf25, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb1c3000), // nop; mov rf26, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb303000), // nop; mov rf24, rf12
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb303000), // nop; mov rf25, rf12
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb303000), // nop; mov rf26, rf12
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb343000), // nop; mov rf24, rf13
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb343000), // nop; mov rf25, rf13
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb343000), // nop; mov rf26, rf13
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb383000), // nop; mov rf24, rf14
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb383000), // nop; mov rf25, rf14
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb383000), // nop; mov rf26, rf14
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb3c3000), // nop; mov rf24, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb3c3000), // nop; mov rf26, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb403000), // nop; mov rf24, rf16
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb403000), // nop; mov rf25, rf16
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb403000), // nop; mov rf26, rf16
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb443000), // nop; mov rf24, rf17
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb443000), // nop; mov rf25, rf17
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb443000), // nop; mov rf26, rf17
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb483000), // nop; mov rf24, rf18
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb483000), // nop; mov rf25, rf18
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb483000), // nop; mov rf26, rf18
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb4c3000), // nop; mov rf24, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb4c3000), // nop; mov rf25, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb4c3000), // nop; mov rf26, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb503000), // nop; mov rf24, rf20
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb503000), // nop; mov rf25, rf20
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb503000), // nop; mov rf26, rf20
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb543000), // nop; mov rf24, rf21
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb543000), // nop; mov rf25, rf21
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb543000), // nop; mov rf26, rf21
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb583000), // nop; mov rf24, rf22
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb583000), // nop; mov rf25, rf22
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb583000), // nop; mov rf26, rf22
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb5c3000), // nop; mov rf24, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb5c3000), // nop; mov rf25, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb5c3000), // nop; mov rf26, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb2c3000), // nop; mov rf24, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb2c3000), // nop; mov rf25, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb2c3000), // nop; mov rf26, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb2c3000), // nop; mov rf24, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb2c3000), // nop; mov rf25, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb2c3000), // nop; mov rf26, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb2c3000), // nop; mov rf24, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb2c3000), // nop; mov rf25, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb2c3000), // nop; mov rf26, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb2c3000), // nop; mov rf24, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb2c3000), // nop; mov rf25, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb2c3000), // nop; mov rf26, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb1c3000), // nop; mov rf24, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb1c3000), // nop; mov rf25, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb1c3000), // nop; mov rf26, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb1c3000), // nop; mov rf24, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb1c3000), // nop; mov rf25, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb1c3000), // nop; mov rf26, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb1c3000), // nop; mov rf24, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb1c3000), // nop; mov rf25, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb1c3000), // nop; mov rf26, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb1c3000), // nop; mov rf24, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb1c3000), // nop; mov rf25, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb1c3000), // nop; mov rf26, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb3c3000), // nop; mov rf24, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb3c3000), // nop; mov rf26, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb3c3000), // nop; mov rf24, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb3c3000), // nop; mov rf26, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb3c3000), // nop; mov rf24, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb3c3000), // nop; mov rf26, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb3c3000), // nop; mov rf24, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb3c3000), // nop; mov rf26, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb4c3000), // nop; mov rf24, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb4c3000), // nop; mov rf25, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb4c3000), // nop; mov rf26, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb4c3000), // nop; mov rf24, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb4c3000), // nop; mov rf25, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb4c3000), // nop; mov rf26, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb4c3000), // nop; mov rf24, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb4c3000), // nop; mov rf25, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb4c3000), // nop; mov rf26, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb4c3000), // nop; mov rf24, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb4c3000), // nop; mov rf25, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb4c3000), // nop; mov rf26, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb5c3000), // nop; mov rf24, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb5c3000), // nop; mov rf25, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb5c3000), // nop; mov rf26, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb5c3000), // nop; mov rf24, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb5c3000), // nop; mov rf25, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb5c3000), // nop; mov rf26, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb5c3000), // nop; mov rf24, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb5c3000), // nop; mov rf25, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb5c3000), // nop; mov rf26, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb5c3000), // nop; mov rf24, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb5c3000), // nop; mov rf25, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb5c3000), // nop; mov rf26, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb203000), // nop; mov rf24, rf8
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb203000), // nop; mov rf25, rf8
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb203000), // nop; mov rf26, rf8
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb243000), // nop; mov rf24, rf9
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb243000), // nop; mov rf25, rf9
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb243000), // nop; mov rf26, rf9
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb283000), // nop; mov rf24, rf10
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb283000), // nop; mov rf25, rf10
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb283000), // nop; mov rf26, rf10
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb2c3000), // nop; mov rf24, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb2c3000), // nop; mov rf25, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb2c3000), // nop; mov rf26, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb103000), // nop; mov rf24, rf4
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb103000), // nop; mov rf25, rf4
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb103000), // nop; mov rf26, rf4
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb143000), // nop; mov rf24, rf5
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb143000), // nop; mov rf25, rf5
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb143000), // nop; mov rf26, rf5
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb183000), // nop; mov rf24, rf6
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb183000), // nop; mov rf25, rf6
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb183000), // nop; mov rf26, rf6
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb1c3000), // nop; mov rf24, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb1c3000), // nop; mov rf25, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb1c3000), // nop; mov rf26, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb303000), // nop; mov rf24, rf12
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb303000), // nop; mov rf25, rf12
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb303000), // nop; mov rf26, rf12
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb343000), // nop; mov rf24, rf13
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb343000), // nop; mov rf25, rf13
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb343000), // nop; mov rf26, rf13
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb383000), // nop; mov rf24, rf14
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb383000), // nop; mov rf25, rf14
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb383000), // nop; mov rf26, rf14
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb3c3000), // nop; mov rf24, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb3c3000), // nop; mov rf26, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb403000), // nop; mov rf24, rf16
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb403000), // nop; mov rf25, rf16
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb403000), // nop; mov rf26, rf16
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb443000), // nop; mov rf24, rf17
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb443000), // nop; mov rf25, rf17
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb443000), // nop; mov rf26, rf17
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb483000), // nop; mov rf24, rf18
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb483000), // nop; mov rf25, rf18
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb483000), // nop; mov rf26, rf18
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb4c3000), // nop; mov rf24, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb4c3000), // nop; mov rf25, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb4c3000), // nop; mov rf26, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb503000), // nop; mov rf24, rf20
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb503000), // nop; mov rf25, rf20
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb503000), // nop; mov rf26, rf20
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb543000), // nop; mov rf24, rf21
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb543000), // nop; mov rf25, rf21
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb543000), // nop; mov rf26, rf21
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb583000), // nop; mov rf24, rf22
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb583000), // nop; mov rf25, rf22
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb583000), // nop; mov rf26, rf22
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb5c3000), // nop; mov rf24, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb5c3000), // nop; mov rf25, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb5c3000), // nop; mov rf26, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb2c3000), // nop; mov rf24, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb2c3000), // nop; mov rf25, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb2c3000), // nop; mov rf26, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb2c3000), // nop; mov rf24, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb2c3000), // nop; mov rf25, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb2c3000), // nop; mov rf26, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb2c3000), // nop; mov rf24, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb2c3000), // nop; mov rf25, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb2c3000), // nop; mov rf26, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb2c3000), // nop; mov rf24, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb2c3000), // nop; mov rf25, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb2c3000), // nop; mov rf26, rf11
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb1c3000), // nop; mov rf24, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb1c3000), // nop; mov rf25, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb1c3000), // nop; mov rf26, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb1c3000), // nop; mov rf24, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb1c3000), // nop; mov rf25, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb1c3000), // nop; mov rf26, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb1c3000), // nop; mov rf24, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb1c3000), // nop; mov rf25, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb1c3000), // nop; mov rf26, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb1c3000), // nop; mov rf24, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb1c3000), // nop; mov rf25, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb1c3000), // nop; mov rf26, rf7
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb3c3000), // nop; mov rf24, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb3c3000), // nop; mov rf26, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb3c3000), // nop; mov rf24, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb3c3000), // nop; mov rf26, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb3c3000), // nop; mov rf24, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb3c3000), // nop; mov rf26, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb3c3000), // nop; mov rf24, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb3c3000), // nop; mov rf25, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb3c3000), // nop; mov rf26, rf15
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb4c3000), // nop; mov rf24, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb4c3000), // nop; mov rf25, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb4c3000), // nop; mov rf26, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb4c3000), // nop; mov rf24, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb4c3000), // nop; mov rf25, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb4c3000), // nop; mov rf26, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb4c3000), // nop; mov rf24, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb4c3000), // nop; mov rf25, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb4c3000), // nop; mov rf26, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb4c3000), // nop; mov rf24, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb4c3000), // nop; mov rf25, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb4c3000), // nop; mov rf26, rf19
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb5c3000), // nop; mov rf24, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb5c3000), // nop; mov rf25, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb5c3000), // nop; mov rf26, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb5c3000), // nop; mov rf24, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb5c3000), // nop; mov rf25, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb5c3000), // nop; mov rf26, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb5c3000), // nop; mov rf24, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb5c3000), // nop; mov rf25, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb5c3000), // nop; mov rf26, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001606bb5c3000), // nop; mov rf24, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021984503f718), // fsub rf24, rf28, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001646bb5c3000), // nop; mov rf25, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380021994503f719), // fsub rf25, rf28, rf25; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001686bb5c3000), // nop; mov rf26, rf23
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x3800219a4503f71a), // fsub rf26, rf28, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001806bb603000), // nop; mov r0, rf24
    UINT64_C(0x38001806bb643000), // nop; mov r0, rf25
    UINT64_C(0x38001806bb683000), // nop; mov r0, rf26
    UINT64_C(0x54001806bb619000), // nop; fmul r0, rf24, rf25
    UINT64_C(0x380021a00503f619), // fadd r0, rf24, rf25; nop
    UINT64_C(0x380021a04503f619), // fsub r0, rf24, rf25; nop
    UINT64_C(0x380021a00503f619), // fadd r0, rf24, rf25; nop
    UINT64_C(0x380021a04503f81d), // fsub r0, r0, rf29; nop
    UINT64_C(0x380021a04503f71a), // fsub r0, rf28, rf26; nop
    UINT64_C(0x54001846bb819000), // nop; fmul r1, r0, rf25
    UINT64_C(0x54001886bb698000), // nop; fmul r2, rf26, rf24
    UINT64_C(0x380021a00503f862), // fadd r0, r1, r2; nop
    UINT64_C(0x54001806bb619000), // nop; fmul r0, rf24, rf25
    UINT64_C(0x380021a00503f6a0), // fadd r0, r0, rf26; nop
    UINT64_C(0x3bc016c6bb003000), // nop; mov rf27, 0
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x54001806bb619000), // nop; fmul r0, rf24, rf25
    UINT64_C(0x380021a10503f6e0), // fadd r1, r0, rf27; nop
    UINT64_C(0x380016c6bb843000), // nop; mov rf27, r1
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001806bb6c3000), // nop; mov r0, rf27
    UINT64_C(0x39c021a18503f020), // fmax r1, 0, r0; nop
    UINT64_C(0x380021a08503f721), // fmin r0, r1, rf28; nop
    UINT64_C(0x380021a00503f820), // fadd r0, r0, r0; nop
    UINT64_C(0x39c021a18503f020), // fmax r1, 0, r0; nop
    UINT64_C(0x380021a08503f721), // fmin r0, r1, rf28; nop
    UINT64_C(0x380021a00503f820), // fadd r0, r0, r0; nop
    UINT64_C(0x380021a00503f820), // fadd r0, r0, r0; nop
    UINT64_C(0x39c021a18503f020), // fmax r1, 0, r0; nop
    UINT64_C(0x380021a08503f721), // fmin r0, r1, rf28; nop
    UINT64_C(0x38001206bb803000), // nop; mov rf8, r0
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001246bb803000), // nop; mov rf9, r0
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001286bb803000), // nop; mov rf10, r0
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x380012c6bb803000), // nop; mov rf11, r0
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38001546bb7c3000), // nop; mov rf21, rf31
    UINT64_C(0x38001586bb783000), // nop; mov rf22, rf30
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x54001806bb540000), // nop; fmul r0, rf21, r5
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021980503f020), // fadd rf24, r0, r5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x54001806bb580000), // nop; fmul r0, rf22, r5
    UINT64_C(0x54001846bb820000), // nop; fmul r1, r0, r0
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380015c6bb003000), // nop; mov rf23, r5
    UINT64_C(0x39e071863c03f003), // sub.pushz -, r5, 3; nop
    UINT64_C(0x380821a0b603f861), // or.ifa r0, r1, r1; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x54001846bb800000), // nop; fmul r1, r0, r5
    UINT64_C(0x38002199bc03f862), // exp rf25, r1; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x38001686bb003000), // nop; mov rf26, r5
    UINT64_C(0x39e071863c03f5c1), // sub.pushz -, rf23, 1; nop
    UINT64_C(0x38082199b603f618), // or.ifa rf25, rf24, rf24; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x39c021a08503f019), // fmax r0, 0, rf25; nop
    UINT64_C(0x3800219b8503f6a0), // fmin rf27, r0, rf26; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021a04503f200), // fsub r0, rf8, r5; nop
    UINT64_C(0x54001846bb81b000), // nop; fmul r1, r0, rf27
    UINT64_C(0x380021880503f021), // fadd rf8, r1, r5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021a04503f240), // fsub r0, rf9, r5; nop
    UINT64_C(0x54001846bb81b000), // nop; fmul r1, r0, rf27
    UINT64_C(0x380021890503f021), // fadd rf9, r1, r5; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021a04503f280), // fsub r0, rf10, r5; nop
    UINT64_C(0x54001846bb81b000), // nop; fmul r1, r0, rf27
    UINT64_C(0x3800218a0503f021), // fadd rf10, r1, r5; nop
    UINT64_C(0x380031883503f209), // vfpack tlbu, rf8, rf9; nop
    UINT64_C(0x380031873503f28b), // vfpack tlb, rf10, rf11; nop
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x54001806bb2c0000), // nop; fmul r0, rf11, r5
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021a10503f020), // fadd r1, r0, r5; nop
    UINT64_C(0x380021a0f503f867), // ftouz r0, r1; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x3800b1863c03f800), // sub.pushn -, r0, r5; nop
    UINT64_C(0x3bc01886bb083000), // nop; mov r2, 2
    UINT64_C(0x39c821a2f903f003), // or.ifa r2, 0, 0; nop
    UINT64_C(0x380071863c03f800), // sub.pushz -, r0, r5; nop
    UINT64_C(0x39c821a2f903f043), // or.ifa r2, 1, 1; nop
    UINT64_C(0x38403186bb03f000), // nop; nop; ldunif
    UINT64_C(0x380021a07d03f022), // shr r0, r5, r2; nop
    UINT64_C(0x39e07186b503f801), // and.pushz -, r0, 1; nop
    UINT64_C(0x39c83186ba03f006), // setmsf.ifa -, 0; nop
    UINT64_C(0x3bc03206bb003000), // nop; mov tlbu, 0
    UINT64_C(0x380031873503f209), // vfpack tlb, rf8, rf9; nop
    UINT64_C(0x380031873503f28b), // vfpack tlb, rf10, rf11; nop
    UINT64_C(0x38203186bb03f000), // nop; nop; thrsw
    UINT64_C(0x38003186bb03f000), // nop; nop
    UINT64_C(0x38003186bb03f000), // nop; nop
};
