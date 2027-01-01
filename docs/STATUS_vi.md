# Tình trạng — sp2recomp v1.0.7

Cập nhật 2027-01-01. **v1.0.7 là phiên bản phát hành PC. Bản game hỗ trợ là USA v5.5.2 (có hỗ trợ Octo Expansion tùy chọn).** Đây vẫn là bản port Windows x64 thử nghiệm.

Tải [bản Windows v1.0.7](https://github.com/bangmcpe3321/sp2recomp/releases/tag/v1.0.7). Xem [nhật ký thay đổi](../CHANGELOG.md) và [hướng dẫn chơi](../v552/docs/PORTABLE-WINDOWS.md).

## Kiểm tra đã xác minh

- **Gói Windows x64 portable (`sp2recomp-v1.0.7-Windows-x64.zip`)**: đạt kiểm tra PE (`DllCharacteristics 0x8140`, không import `VCRUNTIME140`/`XINPUT1_3`), kiểm tra portable ISA (`0` lệnh AVX2 `ymm` trên toàn bộ `30` file `.o` portable), `ffx_smoke_test.exe` (`4/4 PASS`, `0` lỗi) và kiểm tra sạch dữ liệu (`0` ROM, khóa, save, log hoặc cache cá nhân).
- **Easy Setup mới trên RecompLauncher & Tutorial**: đã xác minh từ đầu đến cuối ở đường dẫn ngắn (ví dụ `C:\sp2recomp-v1.0.7-Windows-x64`) gồm giải nén USA v5.5.2, chuẩn bị shader (`29.741` shader, `0` lỗi), chạy qua Rust Boot Menu, Việt hóa (`Tiếng Việt`), biểu tượng nút PC, FSR 3.1 Frame Generation (`~118–121 FPS`) và lặn mực ổn định.
- **Gameplay & Hiệu năng (RTX 3060 Laptop GPU + Ryzen 5 5600H)**:
  - **Trận cuối NILS Statue (`Fld_OctBoss_OctMsn`)**: 5 đợt tối ưu NVN giảm thời gian `replay + fence` ổn định **-52,4%** (`10,38 ms/f` -> `4,94 ms/f`, `0` lỗi Vulkan/FFX).
  - **Hero Mode / DJ Octavio (`Fld_BossLastKing_Msn`)**: đã xác minh ánh sáng đấu trường chuẩn (hết lỗi hồng chói) qua phiên chơi thực tế hơn 10 phút.
  - **Tutorial, Octo Canyon, Phòng Thử Vũ Khí, Salmon Run, Inkopolis Square, Octo Expansion**: đồ họa, điều khiển và lặn mực hoạt động bình thường.
  - **Chơi trực tuyến OpenPak (`recomp-sp2`)**: đã xác minh đăng nhập OAuth 2.0 PKCE, vòng xoay màn BCAT trực tiếp, kiểm tra NAT hai IP và vào sảnh ghép trận; trận P2P thực tế phụ thuộc lượng người chơi đang online và cấu hình UDP/NAT.

## Thay đổi trong v1.0.7

- **Chơi trực tuyến OpenPak (tùy chọn)**: bổ sung backend OAuth 2.0 PKCE + BAAS + BCAT + Legacy Pia/NEX (`v552/runtime/src/online_provider.{h,cpp}`, `local_nex.cpp`, `lan.cpp`, `svc_account.cpp`), vòng xoay màn 2 giờ & Splatfest trực tiếp, kiểm tra NAT hai IP (`nncs1`/`nncs2`) và đổi tên người chơi, song song với chế độ Offline và Radmin LAN.
- **Rust Boot Menu (`sp2-boot-menu`)**: launcher Win32 viết bằng Rust (`v552/tools/rust/sp2-boot-menu`) cho phép chọn chế độ chơi (Offline / Radmin LAN / OpenPak), FSR 3.1 Frame Gen, độ phân giải handheld/ultrawide/cố định, async replay, mouse gyro, tay cầm Switch Pro, ngôn ngữ, biểu tượng nút PC, tên nhân vật, toàn màn hình và hiện FPS.
- **AMD FidelityFX FSR 3.1 Frame Generation**: tích hợp FidelityFX SDK v1.1.4 Optical Flow + Frame Interpolation (`FfxOpticalFlow` + `FfxFrameInterpolation`, kết hợp depth + camera motion vector + HUDless pass) để nhân đôi FPS tùy chọn (`NX_FRAME_GEN=1`).
- **5 đợt tối ưu renderer NVN**:
  - `VK_EXT_extended_dynamic_state3`, `VK_EXT_vertex_input_dynamic_state`, cache pipeline `FastEds3Key`, cache layout 2048 ô, tra cứu pool GPU lock-free, cache `guest_bytes()`, bỏ qua lệnh trạng thái trùng lặp và cấp phát descriptor theo slab 16 bộ.
  - Ring write-back `HOST_CACHED` 64 MiB cho linear texture readback (`NX_ASYNC_LINEAR_READBACK=1`) kèm đồng bộ `gpu_wait()`/`gpu_serial()` (sửa triệt để lỗi ánh sáng hồng chói ở Hero Mode / DJ Octavio).
  - Cache upload tĩnh ReBAR ping-pong dùng `MEM_WRITE_WATCH` của Windows + bộ theo dõi `g_tex_watches` chính xác bỏ qua 99,5% lượt quét CPU cho font atlas.
  - Occlusion query ngay trong render pass (`nvn_counter_timestamps.h`) giảm hàng trăm lần ngắt render pass mỗi khung hình, đồng thời giữ đồng bộ kết quả occlusion (`NX_ASYNC_COUNTERS=0` mặc định) để lặn mực ổn định 100%.
  - Dùng chung cache Vulkan pipeline giữa các mod không đổi shader (ngôn ngữ/nút bấm) + kèm file hạt giống `known-pipelines-v1.bin`.
- **Việt hóa, Điều khiển & Tính năng thêm**:
  - Việt hóa 100% (330 file `.msbt` / 8.992 chuỗi) kèm hỗ trợ font `.bfotf` (`Tiếng Việt`).
  - Bộ biểu tượng nút PC (`Keyboard & Mouse`, `Xbox`, `PlayStation`; Kenney Input Prompts 1.5A + bố cục từ `PintoBeanV/Splat2nRecomp`).
  - Mouse gyro trục Z dùng Raw Input (`v552/runtime/src/mouse_gyro.h`, ghi nhận `PintoBeanV/Splat2nRecomp`).
  - Bot AI 4v4 Turf War ngoại tuyến kèm NEX/BCAT cục bộ (`v552/tools/rust/sp2-local-nex`), Discord Rich Presence tùy chọn (mặc định Tắt) và menu chuyển màn `F8` chỉ dành cho dev (`NX_DEV_MENU=1`, mặc định ẩn).

## Giới hạn còn lại

- **Độ dài đường dẫn cài đặt**: hãy giải nén ZIP vào thư mục ngắn (ví dụ `C:\sp2recomp-v1.0.7-Windows-x64`) trước khi chạy RecompLauncher Easy Setup để tránh `hactool.exe` gặp giới hạn 260 ký tự `MAX_PATH` của Windows.
- **Hiệu năng & độ ổn định**: chưa bảo đảm 60 FPS gốc (khi tắt Frame Gen) hoặc không crash trong mọi màn chơi. Lần đầu vào màn mới (ví dụ các bản đồ Salmon Run) vẫn có thể khựng nhẹ khi biên dịch shader/pipeline vào cache.
- **Shader từ chối dịch**: vẫn còn 7 shader không nghiêm trọng bị từ chối do stage/header trong workload kiểm thử.
- **Phần cứng / Hệ điều hành**: chưa xác minh trên GPU AMD Radeon, Intel GPU, máy RAM 8 GB, Linux/Proton/Steam Deck hoặc macOS.
- **Chơi trực tuyến**: chế độ OpenPak đang ở mức thử nghiệm; Windows Firewall cần cho phép UDP cho socket Pia P2P, và độ ổn định chơi chéo với Switch đang tiếp tục được thử nghiệm trực tiếp.

## Setup và dữ liệu

Dùng **Easy Setup** trong RecompLauncher **0.95.0-beta.1 trở lên** sau khi giải nén ra đường dẫn ngắn. NUP hoặc thư mục đã gộp cần có sẵn USA v5.5.2. File XCI/NSP mã hóa cần update v5.5.2 tương ứng và khóa từ máy Switch của bạn; DLC Octo Expansion chọn trong **Add-ons**.

Toàn bộ dữ liệu người chơi nằm trong `recompdata\` (`game`, `saves`, `cache`, `logs`, `mods`). Hãy sao lưu `recompdata\saves\` trước khi nâng cấp. Nếu nghi cache hỏng sau khi sửa asset, đóng game và chạy **Verify Repair.cmd** (hoặc **Prepare Shaders.cmd**).

Xem [tình trạng tiếng Anh đầy đủ](STATUS.md), [ghi chú v1.0.6](releases/v1.0.6.md) và [lịch sử cũ](README-history_vi.md).
