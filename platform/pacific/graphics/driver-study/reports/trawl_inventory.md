# Trawl inventory: Adreno 512.x Vulkan builds newer than 384/415 with A530 / A540 code

Scope: static analysis only; nothing downloaded was executed or loaded. All verdicts below are tagged
MEASURED (read from bytes of a blob we hold), SITE (read from vulkan.gpuinfo.org pages), INFERRED or NOT OBTAINED.
Working dirs: downloads `work/trawl/`, scripts `tools2/`, intermediate output `reports/`.

## 0. Bottom line

* MEASURED: Qualcomm compiles the Vulkan blob per GPU family. A blob either contains the A5x device class
  (chip gate `cmp id,#0x40021c` (=0x400000+540) followed by a jump table on `id-0x4001f8` covering 504..530) or it does not.
  The A5x-family blob supports ALL of 504/505/506/508/509/510/512/530/540 at once; there is no "A530 dropped, A540 kept" build.
  A6x-family blobs (vulkan.sdm845/sm8150/..., and the larger `vulkan.adreno.so`) contain no code reference to any A5x id.
  The "Adreno (TM) 530" style name strings are NOT evidence either way (absent from A5x builds >= 501, present in some A6x builds).
* MEASURED: seven A5x-capable builds newer than 415 are publicly obtainable from vendor trees: 490 (one build) and 502 (five builds, Oct 2020 .. Jul 2024).
  Two intermediate ones (385, 401) sit between 384 and 415. All contain both the A530 and the A540 code paths.
* SITE: A5x builds 393 (Oculus Go stock), 454, 472, 529 and 555 (Quest 1) exist in the field but no binary was found in any allowed source (see section 5).
* MEASURED: none of the builds, including the July 2024 502 build, fixes the known draw-time stale-layout table crash (details in diff_chain.md, section 2b).

## 1. A5x-capable builds (the candidates), version order

"A530"/"A540" columns: address of a `movz/movk` (or derived) construction of the internal id 0x400212 (530) / 0x40021c (540)
in executable code, MEASURED with `tools2/chipids2.py` / `tools2/gate.py`; "gate" = the device-class feature gate function.
Cross-check, MEASURED with `tools2/chipids.py` on each set's libgsl.so: the KGSL chip table contains
0x05030000..0x05030004 (A530 v1..v3.x) and 0x05040000/0x05040001 (A540) in every libgsl examined
(384 @0x83068.., 415 @0x83954.., 415/994be9a @0x83aa4.., 490 @0xb5a5c.., 502/03dd3ba @0xb5f54.., 502/015159c @0xb5ee0..,
502/3b5766d @0xb5f54.., 502/a61af92 @0xb63d8.., 502/21785fd @0xb7e2c..). So libgsl also still accepts both chips.

| ver | git build (Driver Build) | date | compiler | size | sha256 (first 16) | GNU build-id (first 16) | SONAME | A5x code ids found (movk/switch) | A530 | A540 | sources (repo [branches]) |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 384.0 | 4a00b69 | 04/09/19 | EV031.26.06.00 | 1616136 | f6458b294b40e0d6 | 6d49c7cf2544f53b | vulkan.msm8996.so | 504,506,508,509,510,518,530,540 | YES @160620,16f824 | YES gate@e5614 | TheMuppets/pv_google:marlin [17.0,17.1,18.1,19.1]; TheMuppets/pv_google:sailfish [17.0,17.1,18.1,19.1]; TheMuppets/pv_google_marlin [20,21,22.0,22.1,22.2]; TheMuppets/pv_google_sailfish [20,21,22.0,22.1,22.2] |
| 385.0 | bc00834 | 04/11/19 | EV031.26.07.00 | 1616136 | 44af4b7e172c65bf | 3337afa6d52010b0 | vulkan.msm8998.so | 504,506,508,509,510,518,530,540 | YES @160630,16f834 | YES gate@e561c | TheMuppets/pv_google:taimen [17.1]; TheMuppets/pv_google:walleye [17.1] |
| 401.0 | 436c23c | 06/19/19 | EV031.26.14.00 | 1465400 | f26adf75178dafec | 179b0d40a0da841b | vulkan.msm8998.so | 504,506,508,509,510,518,530,540 | YES @140024,14d6f0 | YES gate@cd37c (540 derived: 510+0x1e) | TheMuppets/pv_essential:mata [18.1,19.1]; TheMuppets/pv_essential_mata [20]; TheMuppets/pv_oneplus:msm8998-common [17.0] |
| 415.0 | db2191a | 08/29/19 | EV031.27.05.00 | 1629048 | 7f05621e47f6b1ae | c0b39b7c94165ce4 | vulkan.sdm660.so | 504,506,508,509,510,518,530,540 | YES @162228,171e88 | YES gate@e853c | TheMuppets/pv_motorola:nash [17.1,18.1,19.1]; TheMuppets/pv_motorola:sdm660-common [17.1,18.1,19.1]; TheMuppets/pv_motorola_msm8998-common [20,21,22.0,22.1,22.2] |
| 415.0 | 7c13572 | 09/26/19 | EV031.27.05.01 | 1629048 | cbd974579bd8bd46 | 2a1feb86c1cd6fca | vulkan.msm8996.so | 504,506,508,509,510,518,530,540 | YES @162230,171e90 | YES gate@e853c | TheMuppets/pv_leeco:msm8996-common [17.0] |
| 415.0 | 7c13572 | 09/26/19 | EV031.27.05.01 | 1655296 | e36aeb4937c49e46 | 2a1feb86c1cd6fca | vulkan.msm8996.so | 504,506,508,509,510,518,530,540 | YES @162230,171e90 | YES gate@e853c | TheMuppets/pv_oneplus:oneplus3 [17.0] |
| 415.0 | f2ab992 | 09/28/19 | EV031.27.05.01 | 1629048 | 9a3afa623b5833ad | cdf4669e8aa5a388 | vulkan.sdm660.so | 504,506,508,509,510,518,530,540 | YES @162230,171e90 | YES gate@e853c | TheMuppets/pv_nokia:sdm660-common [17.1,18.0,18.1,19.1]; TheMuppets/pv_nokia_sdm660-common [20,21,22.0,22.1,22.2]; TheMuppets/pv_nubia:nx611j [19.1]; gitlab:the-muppets/pv_xiaomi:sdm660-common [17.1,18.0,18.1,19.0,19.1] |
| 415.0 | f2ab992 | 09/28/19 | EV031.27.05.01 | 1672224 | 4843cbf931d12401 | cdf4669e8aa5a388 | vulkan.msm8998.so | 504,506,508,509,510,518,530,540 | YES @162230,171e90 | YES gate@e853c | TheMuppets/pv_essential:mata [18.0] |
| 415.0 | 556d2d7 | 10/15/19 | EV031.27.05.02 | 1461672 | b9645e481500d549 | de0731354f134020 | vulkan.msm8998.so | 504,506,508,509,510,518,530,540 | YES @13f428,14caf4 | YES gate@cdeec (540 derived: 510+0x1e) | TheMuppets/pv_lge_joan-common [20]; TheMuppets/pv_nokia_msm8998-common [21,22.1,22.2] |
| 415.0 | d17bac8 | 10/30/19 | EV031.27.05.02 | 1629048 | 29650fe3e1758efe | 1f4864718390325e | vulkan.msm8953.so | 504,506,508,509,510,518,530,540 | YES @162180,171de0 | YES gate@e846c |  |
| 415.0 | b7efb54 | 10/31/19 | EV031.27.05.02 | 1629048 | 0e646c0e1309b556 | 5a73172c270d61f8 | vulkan.sdm660.so | 504,506,508,509,510,518,530,540 | YES @162180,171de0 | YES gate@e846c | TheMuppets/pv_realme:RMX1801 [17.1]; TheMuppets/pv_sony:nile-common [17.1,18.0,18.1,19.0-old,19.0,19.1]; TheMuppets/pv_sony_nile-common [20,21,22.0,22.1] |
| 415.0 | 7331a27 | 11/13/19 | EV031.27.05.02 | 1655296 | 222383329c5c7073 | 4059f276877a7a61 | vulkan.msm8996.so | 504,506,508,509,510,518,530,540 | YES @162180,171de0 | YES gate@e846c | TheMuppets/pv_oneplus:oneplus3 [17.1,18.1]; TheMuppets/pv_zuk:msm8996-common [17.1,18.1,19.1]; TheMuppets/pv_zuk_msm8996-common [20] |
| 415.0 | 7331a27 | 11/13/19 | EV031.27.05.02 | 1629048 | 62c20a816bdd114e | 4059f276877a7a61 | vulkan.msm8996.so | 504,506,508,509,510,518,530,540 | YES @162180,171de0 | YES gate@e846c | TheMuppets/pv_leeco:msm8996-common [17.1,18.0,18.1]; TheMuppets/pv_lge:msm8996-common [18.1,19.1]; TheMuppets/pv_lge_msm8996-common [20,21,22.0,22.1,22.2]; TheMuppets/pv_xiaomi_msm8996-common [20,21,22.0,22.1,22.2]; gitlab:the-muppets/pv_xiaomi:msm8996-common [17.1,18.0,18.1,19.0,19.1] |
| 415.0 | 7331a27 | 11/13/19 | EV031.27.05.02 | 1629048 | a22c245a19ac9da4 | 4059f276877a7a61 | vulkan.msm8953.so | 504,506,508,509,510,518,530,540 | YES @162180,171de0 | YES gate@e846c | TheMuppets/pv_asus:X01AD [18.1]; TheMuppets/pv_lenovo:kuntao [17.1,18.1]; TheMuppets/pv_motorola:griffin [17.1,18.1]; TheMuppets/pv_xiaomi_msm8953-common [20]; TheMuppets/pv_xiaomi_onclite [20,21,22.2] … |
| 415.0 | 7331a27 | 11/13/19 | EV031.27.05.02 | 1672241 | f0e9e49f59cc37c8 | 4059f276877a7a61 | vulkan.msm8996.so | 504,506,508,509,510,518,530,540 | YES @162180,171de0 | YES gate@e846c | TheMuppets/pv_zte_axon7 [22.2] |
| 415.0 | 7331a27 | 11/13/19 | EV031.27.05.02 | 1672241 | f00e104ebeb2fefe | 4059f276877a7a61 | vulkan.msm8996.so | 504,506,508,509,510,518,530,540 | YES @162180,171de0 | YES gate@e846c |  |
| 415.0 | 7331a27 | 11/13/19 | EV031.27.05.02 | 1629048 | 90a1330fbd3bf50d | 3d445b540111563b | vulkan.msm8937.so | 504,506,508,509,510,518,530,540 | YES @162180,171de0 | YES gate@e846c | TheMuppets/pv_motorola:msm8937-common [17.1,18.1] |
| 415.0 | 6209c5d | 12/12/19 | EV031.27.05.03 | 1469880 | 904ce44cd954fa20 | 5b6f1c4e8e9b906b | vulkan.msm8998.so | 504,506,508,509,510,518,530,540 | YES @141be4,14f2b0 | YES gate@cfc5c (540 derived: 510+0x1e) | TheMuppets/pv_essential_mata [21,22.0,22.1,22.2]; TheMuppets/pv_fxtec_pro1 [20,21,22.0,22.1,22.2]; TheMuppets/pv_lge_joan-common [21,22.1,22.2]; TheMuppets/pv_nubia_msm8998-common [21,22.2]; TheMuppets/pv_oneplus:msm8998-common [17.1,18.0,18.1,19.1] … |
| 415.0 | 62c5104 | 02/22/20 | EV031.27.05.06 | 1641352 | 3fe017beb2ae7aee | 3ce806940ec07c75 | vulkan.sdm660.so | 504,506,508,509,510,518,530,540 | YES @165230,174e90 | YES gate@eacdc | TheMuppets/pv_bq_sdm660-common [20] |
| 415.0 | 961b24f | 02/24/20 | EV031.27.05.06 | 1641352 | 6196e80f85992cef | 2397975d4053c439 | vulkan.msm8953.so | 504,506,508,509,510,518,530,540 | YES @165230,174e90 | YES gate@eacdc | TheMuppets/pv_motorola:sdm632-common [17.1,18.1,19.1]; TheMuppets/pv_motorola:addison [18.1]; TheMuppets/pv_motorola:albus [18.1]; TheMuppets/pv_motorola_sdm632-common [20,21,22.0,22.1,22.2,23.0] |
| 415.0 | 994be9a | 05/28/20 | EV031.27.05.10 | 1641384 | a0ded6d40298f165 | 27febbc19d8437fc | vulkan.msm8953.so | 504,506,508,509,510,518,530,540 | YES @165530,175198 | YES gate@eaf5c | TheMuppets/pv_bq:bardock [17.1,18.0]; TheMuppets/pv_bq:bardockpro [17.1,18.0]; TheMuppets/pv_bq:msm8953-common [18.1,20]; TheMuppets/pv_bq_msm8953-common [20,21]; TheMuppets/pv_fairphone:FP3 [17.1] |
| 415.0 | bebbbfe | 06/11/20 | EV031.27.05.06 | 1641384 | 7b5b4c57e10db68d | ce7e65b6e620aa03 | vulkan.msm8953.so | 504,506,508,509,510,518,530,540 | YES @1652b8,174f18 | YES gate@eacdc | TheMuppets/pv_vsmart_casuarina [22.2] |
| 415.0 | d89d057 | 09/28/20 | EV031.27.05.01 | 1629048 | ebd96ebb95912307 | 345fac0217f0a2ea | vulkan.sdm660.so | 504,506,508,509,510,518,530,540 | YES @162230,171e90 | YES gate@e853c | TheMuppets/pv_asus:sdm660-common [18.1,19.1]; TheMuppets/pv_asus_sdm660-common [20] |
| 415.0 | b8c7dac | 01/20/21 | EV031.27.05.02 | 1629048 | 35de99db046a4c34 | 0e07bd719fa86e38 | vulkan.sdm660.so | 504,506,508,509,510,518,530,540 | YES @162180,171de0 | YES gate@e846c | TheMuppets/pv_sony_nile-common [22.2] |
| 0490.0 | e883189 | 09/02/20 | EV031.31.04.00 | 1379664 | fd7320e5c69f9e7c | 72db396c8baadb53 | vulkan.adreno.so | 504,506,508,509,510,518,530,540 | YES @1032a4,1133e0 | YES gate@8b4c4 | TheMuppets/pv_google_taimen [22.2]; TheMuppets/pv_google_walleye [22.2] |
| 0490.0 | e883189 | 09/02/20 | EV031.31.04.00 | 1379664 | d0bd1a5a63739f14 | 72db396c8baadb53 | vulkan.adreno.so | 504,506,508,509,510,518,530,540 | YES @1032a4,1133e0 | YES gate@8b4c4 | TheMuppets/pv_google:taimen [18.1,19.0,19.1]; TheMuppets/pv_google:walleye [18.1,19.0,19.1]; TheMuppets/pv_google_taimen [20,21,22.0,22.1]; TheMuppets/pv_google_walleye [20,21,22.0,22.1] |
| 0502.0 | 03dd3ba | 10/28/20 | EV031.32.02.02 | 1410512 | 6d79a3f52f5a7231 | 719908770cc86105 | vulkan.adreno.so | 504,506,508,509,510,518,530,540 | YES @1099bc,119af8 | YES gate@8fe14 | TheMuppets/pv_10or_G [20]; TheMuppets/pv_samsung:gtowifi [19.1]; TheMuppets/pv_xiaomi_mithorium-common [19.1,20,21,22.0,22.1,22.2,23.0,23.2]; gitlab:the-muppets/pv_xiaomi:mithorium-common [19.1] |
| 0502.0 | 015159c | 04/26/21 | EV031.32.02.09 | 1418088 | 2b9f1e907f96d2b8 | b67436434bc89b0a | vulkan.adreno.so | 504,506,508,509,510,518,530,540 | YES @10b404,11b540 | YES gate@8f6f4 | TheMuppets/pv_asus_sdm660-common [22.1]; TheMuppets/pv_xiaomi_sdm660-common [20,21,22.2] |
| 0502.0 | 3b5766d | 07/20/21 | EV031.32.02.12 | 1402592 | 5097b96a42af4f3b | 70c92a1ed038bb3f | vulkan.adreno.so | 504,506,508,509,510,518,530,540 | YES @107f94,1180d0 | YES gate@8e370 | TheMuppets/pv_fairphone:FP3 [18.1,18.1,19.1,19.1]; TheMuppets/pv_fairphone_FP3 [20,20,21,21,22.1,22.1,22.2,22.2] |
| 0502.0 | a61af92a49 | 05/31/22 | EV031.32.02.17 | 1403392 | a512277eabec6fc0 | 5c5159ea438e2732 | vulkan.adreno.so | 504,506,508,509,510,518,530,540 | YES @105950,105ab0 | YES gate@8db38 | TheMuppets/pv_asus_sdm660-common [21] |
| 0502.0 | 21785fdc09 | 07/22/24 | EV031.32.02.17 | 1496528 | 4fff2eaf0d922c79 | fd286590869a189b | vulkan.adreno.so | 504,506,508,509,510,512,518,530,540 | YES @11ebc0,11ecb4 | YES gate@984b8 | TheMuppets/pv_sony_nile-common [23.0,23.1,23.2] |

Notes
* The ids column lists every constant 0x400000+n in the range 504..540 that the code builds; 518 is such a constant but not an Adreno model number (its meaning was not decoded).
* 384 4a00b69 f6458b29... is byte-identical to the blob currently on the device (GNU build-id 6d49c7cf2544f53b...).
* Rows sharing a GNU build-id but differing in sha256/size are the same code with a different signature/trailer
  (e.g. oneplus3/axon7 415 7331a27 with appended data; taimen lineage-22.2 490 = re-signed copy of the Pixel 2 Android 11 blob).
* Rows with empty "sources" came from repository history walks (`work/trawl/themuppets_hist/SOURCE.txt`).
* Field devices that ran these (SITE): 490 on Pixel 2 / 2 XL (A540, Android 11), Mi 5 / LG G5 (A530);
  502 on Mi 5 Android 11/12/13 (reports 12263, 14311, 19714) and ZUK Z2 Plus Android 13 (18965) = A530;
  Nokia 8, LG V30, Mi 6 = A540. So 502 on A530 and A540 is field-proven. Which kernel those devices ran (3.18 or 4.4 for msm8996 custom ROMs) is not recorded in the reports and was not determined.

### 1.1 Complete driver sets fetched for the candidates (64-bit)

Each directory has SOURCE.tsv (file, size, sha256, git blob sha, URL pinned to commit, branch).

| tag | dir under trawl/ | Vulkan blob | size | sha256 | build | date | GLES (libGLESv2_adreno.so) | libgsl.so |
|---|---|---|---|---|---|---|---|---|
| 415b | set_415_994be9a_bq8953 | vulkan.msm8953.so | 1641384 | a0ded6d40298f1657bcaf3f3d44c2aa8f17d955b7dc4d12151cc11d612a67027 | 994be9a | 05/28/20 | 3505320 B 5058efa50e91, V@415.0 | 1365696 B 8b9d89be0645 |
| 415c | set_415_b8c7dac_nile | vulkan.sdm660.so | 1629048 | 35de99db046a4c342bacd4c931a7cea22161928c41365b63720378eed0853eca | b8c7dac | 01/20/21 | 3505320 B ebece296b554, V@415.0 | 1369856 B d8b99f305f24 |
| 490 | set_p2_490_e883189 | vulkan.adreno.so | 1379664 | d0bd1a5a63739f1497f21b42eb8c29710d16253f0648ad0993b2c936d323abde | e883189 (Ia11ce2d146) | 09/02/20 | 3512376 B e59c4b5afabe, V@0490.0 | 2125912 B d541f7149698 |
| 502a | set_502_03dd3ba_mithorium | vulkan.adreno.so | 1410512 | 6d79a3f52f5a723158958735cf88eba2adbfda65def6e815c086843d35845152 | 03dd3ba (I13854cb805) | 10/28/20 | 3744864 B 0b4175064a89, V@0502.0 | 2129904 B cdaf49847246 |
| 502b | set_502_015159c_xsdm660 | vulkan.adreno.so | 1418088 | 2b9f1e907f96d2b8b75b3a880c7d832f16d82a99d52d569b27b6273941693d1e | 015159c (Idb46f6465a) | 04/26/21 | 3525152 B c311a164399d, V@0502.0 | 2129944 B a8b64fc9b4f1 |
| 502c | set_502_3b5766d_fp3 | vulkan.adreno.so (= vulkan.msm8953.so) | 1402592 | 5097b96a42af4f3bffb823235ad3d7c72100c1d94eedf1e589604b7007023e34 | 3b5766d (Ia5561a03a2) | 07/20/21 | 3526024 B e59edcd1e06b, V@0502.0 | 2129904 B ab6348ec8d27 |
| 502d | set_502_a61af92_asus660 | vulkan.adreno.so | 1403392 | a512277eabec6fc0e54c03b9f069c848fe845893b6d9f10fcd1b10a1c6561709 | a61af92a49 (I8489de798a) | 05/31/22 | 3501016 B 40a128e21aa9, V@0502.0 | 2138096 B b9c4b1091dc2 |
| 502e | set_502_21785fd_nile | vulkan.adreno.so | 1496528 | 4fff2eaf0d922c797af5d4de53f187e3ff46978fa8ea290b672694b8c918de31 | 21785fdc09 (I9643092b8c) | 07/22/24 | 3936960 B a763907ab5ca, V@0502.0 | 1745120 B 36c5f9e15017 |

Source commits (raw.githubusercontent.com, pinned): 415b TheMuppets/proprietary_vendor_bq_msm8953-common@ac312429 (lineage-20);
415c proprietary_vendor_sony_nile-common@1cd4b423 (lineage-22.2); 490 proprietary_vendor_google_taimen@9c42eeca (lineage-22.1; same blob in
taimen/walleye lineage-18.1..22.1 = official Pixel 2 Android 11 RP1A image content); 502a proprietary_vendor_xiaomi_mithorium-common@e264bd19 (lineage-23.2);
502b proprietary_vendor_xiaomi_sdm660-common@79c18dc0 (lineage-22.2; blobs extracted from a Cat S62 Pro "sdm660_64-user 11 RKQ1.210406.002" image per commit text);
502c proprietary_vendor_fairphone_FP3@fa6492b1 (lineage-22.2); 502d proprietary_vendor_asus_sdm660-common@90bb2dce (lineage-21; from Honeywell CT60 "hon660-user-12-94.00.03-0037");
502e proprietary_vendor_sony_nile-common@18226af5 (lineage-23.2; commit text "Mass blob update from HON660-T-95.00.04-(0061)", Honeywell Android 13).

All are AArch64 ELF64 shared objects (bitness: 64). The 32-bit siblings (vendor/lib/hw) exist in the same trees and were not fetched.

### 1.2 Per-candidate compatibility facts (MEASURED unless marked)

| item | 384 (current) | 415 7331a27 | 415b/415c | 490 e883189 | 502a 03dd3ba | 502b 015159c | 502c 3b5766d | 502d a61af92 | 502e 21785fd |
|---|---|---|---|---|---|---|---|---|---|
| SONAME | vulkan.msm8996.so | vulkan.msm8996.so | vulkan.msm8953/sdm660.so | vulkan.adreno.so | vulkan.adreno.so | vulkan.adreno.so | vulkan.adreno.so | vulkan.adreno.so | vulkan.adreno.so |
| compiler string | EV031.26.06.00 | EV031.27.05.02 | EV031.27.05.10 / .02 | EV031.31.04.00 | EV031.32.02.02 | EV031.32.02.09 | EV031.32.02.12 | EV031.32.02.17 | EV031.32.02.17 |
| relocation format | plain RELA | plain RELA | plain RELA | APS2 packed + RELR | APS2 + RELR | APS2 + RELR | APS2 + RELR | APS2 + RELR | APS2 + RELR |
| extra DT_NEEDED vs 384 | - | none | none | none | none | vendor.qti.hardware.display.mapper@2.0/@3.0, android.hardware.graphics.mapper@2.0/@3.0, vendor.qti.hardware.display.mapperextensions@1.1, libhidlbase, libutils | none | same 7 as 502b | same 7 as 502b |
| libgsl extra DT_NEEDED | - | none | none | none | none | libion.so | none | libion.so | libion.so |
| new imports from sibling blobs | - | none | none | gsl_ion_heap_id_mask (libgsl) | + gsl_device_getname (libgsl), validate_resource_memory_layout_metadata (libadreno_utils) | same as 502a + QtiMapper/HIDL symbols | same as 502a | as 502b | as 502b + __system_property_get, getauxval |
| imports dropped | - | none | none | gsl_shared_memory_import, atrace_setup/is_ready, property_get_bool | same | same | same | same | same |
| apiVersion constant in code | 0x401000 only @0x96080 | 0x401000 @0x97108 | 0x401000 @0x973e0 | 0x401000 @0x42548 + 0x401004 @0xe4140 | @0x45598 / @0xea858 | @0x44598 / @0xec2a0 | @0x434a8 / @0xe8e68 | @0x454a0 / @0xeb9ac | @0x457e4 / @0x100b68 |
| apiVersion reported in the field (SITE) | 1.1.87 | 1.1.87 | 1.1.87 | 1.1.128 | 1.1.128 | 1.1.128 | 1.1.128 | 1.1.128 | 1.1.128 (not separately reported; INFERRED from 502) |
| extension name table (entries) | 52 @0x184020 | 56 @0x187020 | 56 | 78 @0x134008 | 80 @0x13b008 | 80 @0x13c008 | 81 @0x139008 | 82 @0x138008 | 82 @0x150de8 |
| KGSL ioctl numbers in libgsl (nr, type 0x09) | 42 | 41 (drops 0x0d) | 47: adds 0x50..0x55 | 47 (same as 415b) | 47 | 47 | 47 | 47 | 47 |
| GLES still exports GL_EXT_semaphore entry points (glGenSemaphoresKHR, glImportSemaphoreFdEXT ...) | yes (6 dynsyms) | NO | NO | NO | NO | NO | NO | NO | NO |
| GLES GL_EXT_memory_object / _fd (glImportMemoryFdEXT etc., 10 dynsyms, name strings) | yes | yes | yes | yes | yes | yes | yes | yes | yes |
| GLES name strings GL_EXT_semaphore / GL_EXT_semaphore_fd | present | absent | absent | absent | absent | absent | absent | absent | absent |

Reading of the table
* apiVersion: the patch number is not a single literal; the code builds 0x401000 (1.1.0) and ORs/adds the header patch elsewhere. Only the
  field reports give the full value. Not recovered statically beyond "1.1.x"; the 0x401004 site in >= 490 was not decoded.
* KGSL ioctls: `tools/ioctls.py` finds ioctl request words built with movz/movk or stored in rodata whose type byte is 0x09. It CAN show
  that a newer libgsl contains a request number the old one lacks. It CANNOT show that a path is reached on A5x, cannot see KGSL_PROP_* ids
  passed to IOCTL_KGSL_DEVICE_GETPROPERTY (0x02), and cannot see struct-size-compatible semantic changes.
  Only difference found: 0x50..0x55 = KGSL sparse ioctls (SPARSE_PHYS_ALLOC/FREE, SPARSE_VIRT_ALLOC/FREE, SPARSE_BIND, GPU_SPARSE_COMMAND; names INFERRED from
  the public msm_kgsl.h numbering), present from the May 2020 415 build on. No timeline (0x58+), aux-command (0x56), recurring-command or fault-report
  ioctls appear in any A5x-family libgsl, i.e. nothing that requires a 4.14+/5.x KGSL was found. Whether the Go 4.4 kernel implements 0x50..0x55 was not checked
  (kernel source not part of this task); they matter only if the driver uses sparse binding.
* 502b/502d/502e will fail to dlopen unless the vendor image provides the QTI display mapper HIDL client libraries listed above and a vendor libion.so.
  502a and 502c (FP3) have exactly the DT_NEEDED set of 384 and are the drop-in-shaped 502 builds.
* Every build >= 490 needs the matching libgsl.so and libadreno_utils.so (new cross-library imports); mixing with 384-era libgsl will not link.
* GLES interop: GL_EXT_semaphore/_fd disappears from the GLES driver at 415 and never returns (through 502e). GL_EXT_memory_object(_fd) stays.
  Any plan that relies on GL<->Vulkan semaphore sharing in the GLES blob (e.g. ANGLE-less GL compositors importing Vulkan sync) is limited to the 384 GLES driver.
  Mixing a 384 GLES blob with a newer Vulkan blob would require both to share one libgsl; not analysed.

## 2. A6x-family and other builds found in the same trawl (not usable: no A5x code)

"none" in the ids column = no executable-code construction of any internal id 0x4001f8..0x40021c (504..540) was found (MEASURED,
`work/trawl/themuppets_chipclass.txt`). Verdict for both chips: supports A530: no, supports A540: no. Limitation: a constant loaded from a
literal pool would be missed by the code scan, but these blobs also lack the A5x jump-table bases, and field reports never show them on A5xx.

| ver | git build (Driver Build) | date | compiler | size | sha256 (first 16) | GNU build-id (first 16) | SONAME | A5x code ids found (movk/switch) | A530 | A540 | sources (repo [branches]) |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 384.0 | 4a00b69 | 04/09/19 | EV031.26.06.00 | 2652440 | 4aa54ae2ea7b9ed2 | e8b6c4432e2a7d6c | vulkan.sdm710.so | none | no | no | TheMuppets/pv_google:bonito [17.0] |
| 384.0 | 4a00b69 | 04/09/19 | EV031.26.06.00 | 2652440 | 2d98c90e863c81f3 | 203351df0394c33c | vulkan.sdm845.so | none | no | no | TheMuppets/pv_google:blueline [17.0]; TheMuppets/pv_google:crosshatch [17.0] |
| 408.0 | bc92c36 | 08/28/19 | EV031.27.02.00 | 2660696 | 976c2c2febdb4906 | e19e0bb4ff6966f1 | vulkan.msmnile.so | none | no | no | TheMuppets/pv_oneplus:sm8150-common [17.1] |
| 415.0 | 34b6654 | 09/27/19 | EV031.27.05.01 | 2673464 | b0221d9ced710023 | 8c36a00776e9e43b | vulkan.sdm845.so | none | no | no | TheMuppets/pv_sony:tama-common [17.1,18.0] |
| 415.0 | 1491fa0 | 10/22/19 | EV031.27.05.02 | 2673464 | c6590325f23ec41e | 85b92f8655d66c49 | vulkan.sdm845.so | none | no | no | TheMuppets/pv_asus:Z01R [17.1] |
| 415.0 | ba734b1 | 11/08/19 | EV031.27.05.02 | 2673464 | 1294fde608e2cd45 | fd3dc8406dd47b59 | vulkan.sdm845.so | none | no | no | TheMuppets/pv_google:blueline [17.1]; TheMuppets/pv_google:crosshatch [17.1] |
| 415.0 | ba734b1 | 11/11/19 | EV031.27.05.02 | 2673464 | 9df30d1443eb496d | aec6e5bd94ca68b4 | vulkan.sdm710.so | none | no | no | TheMuppets/pv_google:bonito [17.1] |
| 415.0 | 72d7805 | 12/20/19 | EV031.27.05.02 | 2673464 | 70cbb7522ab9a86c | c2ceeadcc2af7f7b | vulkan.msmnile.so | none | no | no | TheMuppets/pv_google:coral [17.1] |
| 415.0 | 033a5b0 | 03/11/20 | EV031.27.05.01 | 2673464 | 86aeeaf7b0711b75 | fb5cde5dd88c7210 | vulkan.sdm845.so | none | no | no | TheMuppets/pv_razer:aura [18.1]; gitlab:the-muppets/pv_xiaomi:sdm845-common [17.1,18.0] |
| 415.0 | 05b24e2 | 09/16/20 | EV031.27.05.02 | 2673464 | 620752e7ec06f257 | 173dc674bdb80fb3 | vulkan.sdm845.so | none | no | no | TheMuppets/pv_sony:tama-common [18.1,19.0-old,19.0,19.1]; TheMuppets/pv_sony_tama-common [20,21,22.0,22.1,22.2,23.0] |
| 420.0 | a2b3e74 | 12/11/19 | EV031.27.05.01 | 2710688 | 4557b4a87cc67ab2 | 9030da3eed230860 | vulkan.sdm710.so | none | no | no | TheMuppets/pv_samsung:gts4lv-common [17.1,18.0-old,18.0] |
| 444.0 | a4f08a5 | 05/11/20 | EV031.29.00.07 | 2807360 | ef95ccfea000e719 | df43f7e7a72ba1ee | vulkan.lito.so | none | no | no | TheMuppets/pv_motorola:sm7250-common [17.1]; TheMuppets/pv_oneplus:avicii [17.1] |
| 444.0 | 6fc670f | 10/15/20 | EV031.29.00.16 | 2807160 | b4f7a28b01fb910b | 53f2cfdd2b522898 | vulkan.lito.so | none | no | no | TheMuppets/pv_oneplus:billie [17.1] |
| 0490.0 | 4783c89 | 11/30/20 | EV031.31.04.01 | 1851032 | 9b292a2b619972dd | d071f5196d686b39 | vulkan.adreno.so | none | no | no | TheMuppets/pv_google:barbet [18.1,19.0,19.1]; TheMuppets/pv_google:bramble [18.1,19.0,19.1]; TheMuppets/pv_google:redfin [18.1,19.0,19.1]; TheMuppets/pv_google_barbet [20,21,22.0,22.1,22.2,23.0,23.1,23.2]; TheMuppets/pv_google_redfin [20,21,22.0,22.1,22.2,23.0,23.1,23.2] |
| 0490.0 | 85da404 | 11/30/20 | EV031.31.04.01 | 1851032 | 661a1e8590c6f422 | 4eca9f7b16181c0e | vulkan.adreno.so | none | no | no | TheMuppets/pv_google:coral [18.1,19.0,19.1]; TheMuppets/pv_google:flame [18.1,19.0,19.1]; TheMuppets/pv_google_coral [20,21,22.0,22.1,22.2,23.0,23.1,23.2] |
| 0490.0 | 85da404 | 11/30/20 | EV031.31.04.01 | 1851032 | 1905fad4eb651bcd | 193dfefaf1d55b1f | vulkan.adreno.so | none | no | no | TheMuppets/pv_google:sunfish [18.1,19.0,19.1]; TheMuppets/pv_google_sunfish [20,21,22.0,22.1,22.2,23.0,23.1,23.2] |
| 0490.0 | 781e7d0 | 12/01/20 | EV031.31.04.01 | 1617816 | b0a561253de70750 | 56e6b4e97fc412a0 | vulkan.adreno.so | none | no | no | TheMuppets/pv_google:blueline [18.1,19.0,19.1]; TheMuppets/pv_google:crosshatch [18.1,19.0,19.1]; TheMuppets/pv_google_crosshatch [20,21,22.0,22.1,22.2] |
| 0490.0 | 781e7d0 | 12/01/20 | EV031.31.04.01 | 1617800 | 19daff391b627a78 | 16e83ac8d6a547f6 | vulkan.adreno.so | none | no | no | TheMuppets/pv_google:bonito [18.1,19.0,19.1]; TheMuppets/pv_google:sargo [18.1,19.0,19.1]; TheMuppets/pv_google_bonito [20,21,22.0,22.1,22.2] |
| 0501.0 | 3571974a10 | 09/11/20 | EV031.32.02.00 | 1880000 | 7624b2412afac1ad | e52a46a3b09769b6 | vulkan.adreno.so | none | no | no | TheMuppets/pv_oneplus:sm8250-common [18.1,19.0] |
| 0502.0 | 191610ae03 | 09/17/20 | EV031.32.02.01 | 1888400 | 0981d4093abc2dbd | e28c5be950412164 | vulkan.adreno.so | none | no | no | TheMuppets/pv_motorola:sm7250-common [18.1,19.1]; TheMuppets/pv_motorola_sm7250-common [20]; gitlab:the-muppets/pv_xiaomi:sm8250-common [18.1,19.0] |
| 0502.0 | 3142bdd | 09/22/20 | EV031.32.02.00 | 1885824 | a72be9b97b3d0180 | 8c3a7d73c529d0a3 | vulkan.adreno.so | none | no | no | TheMuppets/pv_nubia:TP1803 [18.1,19.0,19.1] |
| 0502.0 | 95db91f | 09/24/20 | EV031.32.02.01 | 1865624 | 903b8e356d6fe2d4 | f320faf2a2e39992 | vulkan.adreno.so | none | no | no | TheMuppets/pv_asus:Z01R [18.1,19.1]; TheMuppets/pv_lge_sdm845-common [21,22.1,22.2]; TheMuppets/pv_meizu_sdm845-common [22.2]; TheMuppets/pv_shift_axolotl [20,21,22.0,22.1,22.2]; TheMuppets/pv_smartisan_trident [22.2] … |
| 0502.0 | d4cfdf3 | 09/25/20 | EV031.32.02.01 | 1885824 | f41cc687ec17e4cf | d76098d6ec7e9eef | vulkan.adreno.so | none | no | no | TheMuppets/pv_xiaomi_sm6125-common [22.2,23.0,23.1,23.2] |
| 0502.0 | 559e78c | 10/13/20 | EV031.32.02.02 | 1885872 | 9c2ce24c40355019 | 84edb0ea0c6919dc | vulkan.adreno.so | none | no | no | TheMuppets/pv_lenovo:sm8150-common [18.1,19.1]; TheMuppets/pv_lenovo_sm8150-common [20,21,22.1,22.2,23.0,23.1,23.2]; TheMuppets/pv_oneplus:sm8150-common [18.1,19.0] |
| 0502.0 | e1ac91e | 11/17/20 | EV031.32.02.06 | 1885840 | 36315a6f29a653f5 | e6a54a7247dee833 | vulkan.adreno.so | none | no | no | TheMuppets/pv_samsung:sm7125-common [19.1]; TheMuppets/pv_samsung_sm7125-common [20,21,22.1,22.2,23.2] |
| 0502.0 | e1ac91e | 11/17/20 | EV031.32.02.06 | 1885872 | c2d58810b7098398 | 5967e44a83058660 | vulkan.adreno.so | none | no | no | TheMuppets/pv_samsung_a71-common [21,22.0,22.1,22.2,23.0,23.1,23.2] |
| 0502.0 | 4fb6cde | 12/15/20 | EV031.32.02.06 | 1865592 | ce6e4974a52d5e9f | 766d999939bccf5f | vulkan.adreno.so | none | no | no | TheMuppets/pv_samsung:gts4lv-common [18.1,19.0-old,19.0,19.1] |
| 0502.0 | 16c8186230 | 04/05/21 | EV031.32.02.10 | 1900488 | 0ba7747aa23c7b8e | 96d555dd242d313d | vulkan.adreno.so | none | no | no | TheMuppets/pv_asus:obiwan [18.1]; gitlab:the-muppets/pv_xiaomi:gauguin [18.1,19.0,19.1] |
| 0502.0 | 9fb8420ccd | 05/17/21 | EV031.32.02.12 | 1900624 | 0fe8e0ac7e4a3e10 | e8770a05c9c70eb6 | vulkan.adreno.so | none | no | no | TheMuppets/pv_fairphone:FP4 [19.1]; TheMuppets/pv_motorola:nio [18.1,19.0] |
| 0502.0 | 8e5405b | 05/21/21 | EV031.32.02.10 | 1865600 | 228bb5c7bfa7af02 | 4241a4f23da708f1 | vulkan.adreno.so | none | no | no | TheMuppets/pv_ayn_sdm845-common [22.2]; TheMuppets/pv_lenovo_sdm710-common [21]; TheMuppets/pv_oneplus:sdm845-common [19.1]; TheMuppets/pv_oneplus_sdm845-common [20,21,22.0,22.1,22.2] |
| 0502.0 | 2f950bf | 06/14/21 | EV031.32.02.12 | 1886368 | 4ba8a296f71dd944 | ad99cf1a62a3fd9c | vulkan.adreno.so | none | no | no | TheMuppets/pv_oneplus_sm8150-common [20,21,22.0,22.1,22.2,23.0,23.1,23.2] |
| 0502.0 | d970ca5f2e | 07/14/21 | EV031.32.02.14 | 1900656 | def6893c5824f148 | a396047b26837ed2 | vulkan.adreno.so | none | no | no | TheMuppets/pv_motorola:kiev [18.1,19.1] |
| 0502.0 | 428fbbc7d8 | 09/27/21 | EV031.32.02.15 | 1900656 | 585a99fe0a761ea0 | fd4217e8096cc29c | vulkan.adreno.so | none | no | no | TheMuppets/pv_motorola:sm8250-common [19.1]; TheMuppets/pv_motorola_sm7250-common [21,22.1,22.2,23.0,23.1,23.2]; TheMuppets/pv_motorola_sm8250-common [20,21,22.0,22.1,22.2,23.0,23.1,23.2]; TheMuppets/pv_xiaomi_sm7250-common [22.1,23.0]; gitlab:the-muppets/pv_xiaomi:sm7250-common [19.1] |
| 0502.0 | 5fa70b0888 | 09/29/21 | EV031.32.02.15 | 1887704 | 70431b7e2c0facff | d477e0476b3f000e | vulkan.adreno.so | none | no | no | TheMuppets/pv_samsung_sm6150-common [21,22.2] |
| 0502.0 | db3d445dbc | 10/04/21 | EV031.32.02.16 | 1900664 | e3eeb9d88850d4ee | 55bd14ea9dcb3747 | vulkan.adreno.so | none | no | no | TheMuppets/pv_sony:sm8250-common [19.1]; TheMuppets/pv_xiaomi_sm8250-common [20,21,22.0,22.1,22.2,23.0,23.1,23.2]; gitlab:the-muppets/pv_xiaomi:sm8250-common [19.1] |
| 0502.0 | 193b2ee | 10/07/21 | EV031.32.02.10 | 1899640 | e1e74b21e9d7dd70 | b0f3ce9bf3967e65 | vulkan.adreno.so | none | no | no | TheMuppets/pv_samsung_sm8250-common [21,22.1,22.2] |
| 0502.0 | 5eaa426211 | 10/08/21 | EV031.32.02.16 | 1900656 | 79761c068cdb4976 | 2423be7c94941277 | vulkan.adreno.so | none | no | no | TheMuppets/pv_samsung_gta4l-common [20,21,22.0,22.1,22.2,23.0,23.1,23.2] |
| 0502.0 | 9b824c0bed | 10/09/21 | EV031.32.02.15 | 1887728 | d5334412276bcba8 | 1ccaa182a8b29ad8 | vulkan.adreno.so | none | no | no | TheMuppets/pv_xiaomi_sm6150-common [20,21,22.0,22.1,22.2,23.0,23.1,23.2] |
| 0502.0 | 820d4a4028 | 11/04/21 | EV031.32.02.16 | 1887664 | c15a21f0b3c98462 | 5d159ff101be1a84 | vulkan.adreno.so | none | no | no | TheMuppets/pv_lge_sm8150-common [20,21,22.2] |
| 0502.0 | 83a0eede45 | 11/18/21 | EV031.32.02.15 | 1887392 | b7c082e2afe8baf7 | aaf70ef07edb8a49 | vulkan.adreno.so | none | no | no | TheMuppets/pv_xiaomi_sm6250-common [20,21,22.1,22.2]; TheMuppets/pv_xiaomi_sm8150-common [20,21,22.2,23.2]; gitlab:the-muppets/pv_xiaomi:sm8150-common [19.1] |
| 0502.0 | 1a315fd02c | 12/01/21 | EV031.32.02.16 | 1900656 | 72d8de9e0db5d363 | bcc2fd0c86c71b58 | vulkan.adreno.so | none | no | no | TheMuppets/pv_fxtec:pro1x [19.1]; TheMuppets/pv_fxtec_pro1x [20,21,22.0,22.1,22.2,23.0,23.1,23.2] |
| 0502.0 | 223000e821 | 01/22/22 | EV031.32.02.17 | 1887984 | 65bd2d82d79fc741 | 57d75e9ce52ce606 | vulkan.adreno.so | none | no | no | TheMuppets/pv_motorola:sm6150-common [19.1]; TheMuppets/pv_motorola_sm6150-common [20] |
| 0502.0 | 47421dbee6 | 02/18/22 | EV031.32.02.17 | 1900656 | 90a477b3b68dc0c1 | 280718d3727bd46e | vulkan.adreno.so | none | no | no | TheMuppets/pv_motorola_sm6225-common [20] |
| 0502.0 | 629d727fc2 | 03/08/22 | EV031.32.02.06 | 1887368 | 548a301523cf04b7 | cad7832207d02614 | vulkan.adreno.so | none | no | no | TheMuppets/pv_oneplus:sm8250-common [19.1] |
| 0502.0 | 1159e70389 | 04/08/22 | EV031.32.02.17 | 1900624 | 662d5eb6e9cb87a2 | 1892932a8db0e98e | vulkan.adreno.so | none | no | no | TheMuppets/pv_oneplus_sm8250-common [20] |
| 0502.0 | 9ce6e37eec | 05/31/22 | EV031.32.02.11 | 1887192 | eece12f29a34f2ac | a8ecc2bbff790dcf | vulkan.adreno.so | none | no | no | TheMuppets/pv_oneplus:sm8150-common [19.1] |
| 0525.0 | 0ca1e91994 | 01/11/21 | EV031.35.01.01 | 2180720 | edaccf740a5ca7b1 | 52693a8af6f70da3 | vulkan.adreno.so | none | no | no | TheMuppets/pv_oneplus:sm8350-common [18.1,19.0] |
| 0530.0 | 38bdfd257c | 12/22/20 | EV031.35.01.03 | 2220440 | 354a55687491487f | 21e935063f081dbb | vulkan.adreno.so | none | no | no | TheMuppets/pv_oneplus:dre [19.1] |
| 0530.0 | c91de61166 | 03/01/21 | EV031.35.01.03 | 2224880 | 1da1b9c2771bd74b | 8ef0a773f6957c73 | vulkan.adreno.so | none | no | no | TheMuppets/pv_asus:sake [19.0] |
| 0530.0 | d4b8508a0f | 04/15/21 | EV031.35.01.02 | 2220384 | 8f178484e52dfeb4 | 3e1cb871027e54be | vulkan.adreno.so | none | no | no | TheMuppets/pv_asus:sake [18.1] |
| 0530.0 | 5a9022f91f | 07/26/21 | EV031.35.01.09 | 2228632 | 677320001526a914 | 6f70249591a76603 | vulkan.adreno.so | none | no | no | TheMuppets/pv_oneplus:sm8350-common [19.1]; TheMuppets/pv_oneplus_sm8350-common [20,21] |
| 0530.0 | f3aa497c33 | 12/16/21 | EV031.35.01.11 | 2229248 | 076e4119c9868c10 | 10a7162b86a7462d | vulkan.adreno.so | none | no | no | TheMuppets/pv_motorola:sm7325-common [19.1] |
| 0530.0 | 8382da08aa | 02/18/22 | EV031.35.01.11 | 2229240 | 6ef421409e4ffb26 | d1bb5b6dc386ed18 | vulkan.adreno.so | none | no | no | TheMuppets/pv_asus:sake [19.1]; TheMuppets/pv_xiaomi_sm8350-common [20] |

Also held but older than 384 (not analysed further): 20 x 331, 1 x 328, 1 x 365, and 23 blobs without a version literal (pre-313 style).
Full machine-readable list: `reports/inv_rows.json`; per-file identification `work/trawl/themuppets_ident.txt`.

## 3. Field survey from vulkan.gpuinfo.org (SITE; index of what exists, not a binary source)

Queried the report listing by GPU name. Driver versions seen per GPU (512.x; count of reports in brackets where notable):

| GPU | 512.x versions reported | newest | example devices for the newest |
|---|---|---|---|
| Adreno 530 | 313, 319, 324, 328, 331, 354, 360, 384, 393, 401, 415 (15), 454, 472, 490, 502 | 502 | Xiaomi Mi 5 (Android 11/12/13: reports 12263, 14311, 19714), ZUK Z2 Plus Android 13 (18965) |
| Adreno 540 | 313..331, 380, 385, 401, 415 (24), 454, 490 (13), 502, 529, 555 | 555 | Quest 1 engineering build (12292), OnePlus 5 Android 10 (47699); 529 = Quest 1 public build (11350) |
| Adreno 512 | up to 502 (17 reports) | 502 | sdm660 phones |
| Adreno 509 | up to 490 | 490 | |
| Adreno 508 | up to 415 | 415 | |
| Adreno 506 | up to 502 | 502 | Fairphone 3 Android 13, Samsung tablets |
| Adreno 505 | up to 502 | 502 | |
| Adreno 504 | up to 502 | 502 | |
| Adreno 510 | 331 only | 331 | |

* Oculus Go ("Oculus Pacific", Android 7.1, report 15956): driver 512.393.0, apiVersion 1.0.87, deviceID 0x5030004, 26 device extensions.
* Quest 1 ("AG Mobile Quest", Adreno 540, deviceID 0x5040001): 512.529.0 on public build 15849800145900000 (report 11350) and 512.555.0 on an
  engineering build eng.<user>.20210404 (report 12292), both API 1.1.128, 44 device extensions. Full list: `reports/quest1_extensions.txt`.
* Advertised-extension matrix across 15 field reports (384 .. 555, A530 and A540): `reports/ext_matrix_gpuinfo.txt`.
* The gpuinfo JSON API endpoints returned 404/500; the HTML report pages were parsed instead. The extension-feature section of the saved
  parse is incomplete (cosmetic defect), the extension list itself is complete.

## 4. Where was looked

* TheMuppets on GitHub: all 560 repositories listed from the lineage manifests (branches lineage-17.0 .. lineage-23.2); tree listings of ~115 repositories
  covering msm8996 / msm8998 / sdm660 / sdm630 / msm8953 / msm8937 / msm8952 families and all Google, Sony, Xiaomi, LG, OnePlus, Motorola, Nokia, Asus, BQ,
  Fairphone, Essential, F(x)tec, Nubia, ZTE, LeEco, ZUK, Lenovo, Realme, Samsung trees, via blob-less shallow git fetches (634 branch listings in `work/trawl/_ls/`).
  Every distinct 64-bit `vulkan.*.so` (123 unique git blobs) was downloaded and identified. History walks of ~45 repositories found no further versions.
* TheMuppets on GitLab (`gitlab.com/the-muppets/proprietary_vendor_xiaomi`): branches 17.0 .. 19.1 listed; nothing newer than 415 for A5x.
* vulkan.gpuinfo.org: listing + 15 report pages.
* Sony Open Devices (official): the software-binaries page lists Android 11 / kernel 4.14 archives for yoshino (msm8998, A540; v7, v8a, v9a Feb 2022, ~97-100 MB),
  nile and ganges (sdm630/636). They are behind an end-user licence click-through, so they were NOT downloaded (accepting a licence is the user's decision).
  Their Adreno version is therefore not determined. No Sony archive for tone/loire (msm8996/8956) is listed on the current page.

## 5. Sources refused, unreachable or deliberately not used

| source | outcome |
|---|---|
| GitHub TheMuppets monolithic repos proprietary_vendor_xiaomi, _zte, _oneplus (oneplus3) | not present on GitHub (authentication prompt); GitLab mirror used for xiaomi |
| GitLab the-muppets repos for zte, oneplus_oneplus3, leeco_*, xiaomi_gemini/capricorn/lithium, zuk_z2_row, sony_tone, sony_yoshino-common, motorola_griffin, htc_pme, samsung_msm8996-common | no matching branches or not reachable |
| vulkan.gpuinfo.org JSON API (api/v3/...) | 404 / 500; HTML used |
| Meta developer download page for Quest/Go system images | HTTP 400 to a scripted client; an Oculus CDN id guess returned 404; not obtained |
| Quest 1 firmware archive (last Quest 1 build 49845030443200410) on a third-party file mirror named in a community README | deliberately NOT downloaded: third-party file locker, outside the "vendor trees / official images only" rule |
| "Adreno driver" Magisk modules / turnip-style driver packs | not downloaded; not needed as an index either, gpuinfo gave the version index |
| Sony Open Devices archives | licence click-through; not downloaded (see section 4) |
| Multi-GB factory images (Pixel 2 etc.) | not needed: the Pixel 2 Android 11 blob set is in the taimen/walleye vendor trees |

NOT OBTAINED (binary): 393 (Oculus Go stock), 454, 472 (A5x builds), 529 and 555 (Quest 1). The only practical route for 393 and 529/555 is
`adb pull /vendor/lib64/hw/vulkan.*.so` (plus /vendor/lib64/libgsl.so, libadreno_utils.so, libllvm-glnext.so, egl/libGLESv2_adreno.so) from the user's own Go and Quest 1.
Because the blob is built per GPU family, the Quest 1 build 529/555 (msm8998, A540) almost certainly contains the A530 branch too (INFERRED from every other
A5x-family build examined; not measured).

## 6. Recheck of the Snapdragon 835 vendor trees (26 December 2026)

Question: does any LineageOS-supported 835 device carry an A5x build newer than those in section 1?

* MEASURED: none does. `git ls-remote` on TheMuppets `proprietary_vendor_oneplus_msm8998-common`, `_oneplus_cheeseburger`,
  `_xiaomi_msm8998-common`, `_razer_cheryl`, `_essential_mata`, `_nokia_msm8998-common`, `_lge_joan-common`, `_motorola_msm8998-common`,
  `_fxtec_pro1`, `_google_taimen` and `_google_walleye` shows branches lineage-20 .. lineage-22.2 only (Nokia and LG lack some); no 835 tree
  has a lineage-23.x branch. LineageOS `hudson/lineage-build-targets` builds cheeseburger, dumpling, sagit, chiron, cheryl, mata, nash, NB1,
  joan, taimen and walleye from lineage-22.2.
* MEASURED: on lineage-22.2 the OnePlus 5/5T, Xiaomi Mi 6 / Mi MIX 2 and Razer Phone trees hold the same six 64-bit driver files (identical
  git blob ids). Their `vulkan.msm8998.so` is git blob d762a25f, 1,469,880 bytes, SHA-256
  904ce44cd954fa20847d989317ff2163867ab7bc391360a82c468dd7b91ffc6e, "Driver Build: 6209c5d, Ifdcc64d6e8", compiler EV031.27.05.03:
  the 512.415 build of 12/12/19 already in section 1. Pixel 2 / 2 XL hold 512.490 (section 1). So the newest A5x build in any LineageOS
  835 tree is 490, and the newest in any LineageOS tree at all remains the 502 line from sdm660/msm8953 devices.
* The Snapdragon Galaxy S8 (dreamqlte) is not in the LineageOS build targets and has no TheMuppets tree; not checked further.
* SITE: vulkan.gpuinfo.org report 47699 is a OnePlus 5 (ONEPLUS A5000) on stock Android 10, android.BuildID QKQ1.191014.012,
  BuildVersionIncremental 2012030314, Adreno 540, deviceID 0x5040001, driverVersion 512.555.0, API 1.1.128, 44 device extensions, submitted
  2026-04-08. Every parsed field of that report equals the Quest 1 engineering-build report 12292 (same 44 extensions and revisions).
* MEASURED: the manufacturer's own server still serves the full OxygenOS 10.0.1 package for the OnePlus 5
  (`OnePlus5Oxygen_23_OTA_069_all_2010292138_6700.zip`, 1,942,256,383 bytes, SHA-256
  660db8238cde8734ff6b4b05a0f92f9a7986952b640363e257c6875cb3002954, post-build `10/QKQ1.191014.012/2010292059`). Its
  `/vendor/lib64/hw/vulkan.msm8998.so` is the same 512.415 6209c5d file as above. Kept: `work/trawl/set_oos1001_op5_069_is415/`.
* NOT OBTAINED: a package with the report's build number 2012030314. The manufacturer's update-check service answers 204 to every query
  and its file server gives no listing. Third-party mirrors were not used.
* INFERRED: the phone in report 47699 was running a driver its owner installed (the Quest 1 build), not one the manufacturer shipped.
  The only known home of 512.529 and 512.555 is therefore Quest 1 firmware; the route is a read-only pull from the owner's Quest 1.
