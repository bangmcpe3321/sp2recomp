# sp2recomp

[English](README.md) · **Tiếng Việt**

<a href="https://recomplauncher.com/game/sp2recomp"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>
[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/3672-splatoon-2/)

Bản **Splatoon 2** được biên dịch lại để chạy trực tiếp trên Windows x64,
dùng renderer NVN trên Vulkan. Bản phát triển PC **v1.0.7** sử dụng bản game
**USA v5.5.2** của bạn, có hỗ trợ nhập Octo Expansion tùy chọn.

## Tình trạng

**v1.0.7** bổ sung chơi trực tuyến **OpenPak** tùy chọn (OAuth 2.0 PKCE, BAAS,
vòng xoay màn/Splatfest BCAT trực tiếp, Legacy Pia/NEX), Rust Boot Menu
(`sp2-boot-menu`), **AMD FidelityFX FSR 3.1 Frame Generation**, tối ưu renderer
NVN 5 đợt (EDS3, dynamic vertex input, ReBAR + `MEM_WRITE_WATCH`, sửa ánh sáng
Hero Mode & lỗi lặn mực), Việt hóa 100%, biểu tượng nút PC, mouse gyro trục Z,
bot 4v4 ngoại tuyến và [chơi LAN thử nghiệm](v552/docs/LAN.md).

Xem [tình trạng và các lỗi đã biết](docs/STATUS_vi.md). Port vẫn đang thử nghiệm;
chưa xác nhận 60 FPS ổn định hoặc không crash trong mọi màn chơi.

**v1.0.6** đã cải thiện chuẩn bị renderer, dọn tài nguyên khi thoát màn chơi,
chẩn đoán khởi động, tự giữ chuột và hiển thị toàn màn hình, đồng thời bổ sung
FSR 1 tùy chọn và bảng thiết lập trong game. Xem [ghi chú v1.0.6](docs/releases/v1.0.6.md).

## Chơi game

1. Tải và giải nén [bản Windows x64 v1.0.7](https://github.com/bangmcpe3321/sp2recomp/releases/tag/v1.0.7).
2. Trong RecompLauncher, chọn **Developer → Add a build**, mở thư mục có
   `recomplauncher.json`, rồi chọn **Set Up** với NUP hoặc thư mục game USA v5.5.2.
   XCI/NSP game gốc đã mã hóa cần update v5.5.2 và khóa từ máy Switch của bạn.
   Chọn DLC tùy chọn trong **Add-ons**.
3. Đổi phím tại **Game Settings → Controls**, sau đó nhấn **Play**.

Bản này yêu cầu **RecompLauncher 0.95.0-beta.1 trở lên**.
Chọn ngôn ngữ tại **Game Settings → General**, và thiết lập giảm bộ nhớ tại
**Game Settings → Memory**. Chưa xác nhận chơi ổn định trên máy RAM 8 GB.

Cần Windows 10 x64, driver Vulkan 1.3 và .NET Framework 4.8.
Runtime .NET dùng cho trình biên dịch shader đã được đóng gói sẵn.
Dynamic resolution và ultrawide mặc định **tắt**. Xem
[hướng dẫn sử dụng](v552/docs/PORTABLE-WINDOWS.md) để biết điều khiển và giới hạn RAM.

## Bố cục

| Thư mục | Nội dung |
| --- | --- |
| `v552/` | Source runtime/recompiler hiện tại và công cụ đóng gói Windows |
| `docs/` | Tình trạng hiện tại, ghi chú phát hành và lịch sử phát triển |
| `doc/` | Tài liệu nghiên cứu game và nền tảng |
| `port/` | Phần dựng lại engine và kiểm tra trước đây |
| `tools/` | Công cụ phân tích, bản vá runtime và launcher độc lập trước đây |

Không commit dữ liệu game, khóa, save, C++ sinh từ game, cache hoặc sản phẩm build.

## Build

Xem [cách build và đóng gói](v552/README.md). Bản này dùng
`sp2recomp-helper.exe` riêng; launcher độc lập đang cài vẫn giữ nguyên
file thực thi và cấu hình riêng.

## PC thử nghiệm

Đây là máy phát triển, chưa phải cấu hình tối thiểu đã xác nhận.

**Chưa thử nghiệm chơi game trên GPU AMD Radeon.** Game được thử nghiệm trên GPU
NVIDIA bên dưới; CPU AMD Ryzen và Radeon tích hợp trong máy không đồng nghĩa với
việc đã xác nhận khả năng tương thích GPU AMD.

| Thành phần | Cấu hình |
| --- | --- |
| CPU | AMD Ryzen 5 5600H, 6 nhân / 12 luồng |
| GPU | NVIDIA GeForce RTX 3060 Laptop GPU, 6 GB VRAM |
| GPU tích hợp | AMD Radeon Graphics |
| RAM | 16 GiB, sử dụng được khoảng 15,4 GiB |
| Hệ điều hành | Windows 10 IoT Enterprise LTSC, build 19044, x64 |
| Driver NVIDIA | 617.42 |

## Giấy phép và đóng góp

Bạn cần bản game tự dump. Không cung cấp dữ liệu game, khóa hoặc save. Dự án
không liên kết với Nintendo. Công cụ và ghi chú gốc trong kho này sử dụng
[GNU General Public License v3](LICENSE). Runtime và recompiler được nhập
giữ nguyên [giấy phép MIT upstream](v552/LICENSE-Wonder-MIT); các thành phần
launcher có giấy phép riêng sẽ giữ nguyên điều khoản của chúng. Artwork của
launcher không thuộc các giấy phép source.

### Ghi nhận đóng góp

- **[Azlekayn](https://github.com/azlekayn)** ([Inksplash2](https://github.com/azlekayn/Inksplash2)) — bản port Linux và Steam Deck, các bản sửa runtime/recompiler, công cụ input PC & input theo kịch bản, kiểm thử boot/tutorial, nghiên cứu Vulkan và mạng.
- **[PintoBeanV](https://github.com/PintoBeanV/Splat2nRecomp)** (`Splat2nRecomp`, GPL-3.0) — công thức mouse gyro trục Z (`Rz(yaw)*Rx(pitch)` SixAxis trong `v552/runtime/src/mouse_gyro.h`) và bố cục ô `GambitPic.bffnt` cho biểu tượng nút PC.
- **[OpenPak](https://openpak.org)** (**`tobagin`**) — hợp tác hỗ trợ chơi trực tuyến tùy chọn (`recomp-sp2`), OAuth 2.0 PKCE / BAAS / BCAT Recomp API, kiểm tra NAT hai IP và chơi chéo Legacy Pia/NEX với máy Switch.
- **Runtime NVN/recompiler upstream** — static recompiler và renderer NVN trên Vulkan được nhập ([Giấy phép MIT](v552/LICENSE-Wonder-MIT)).
- **[AMD FidelityFX SDK v1.1.4](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK)** (Giấy phép MIT) — FSR 3.1 Optical Flow và Frame Interpolation (`FfxOpticalFlow` + `FfxFrameInterpolation`).
- **[Kenney Input Prompts 1.5A](https://kenney.nl/assets/input-prompts)** (CC0 1.0) — bộ biểu tượng nút Keyboard & Mouse, Xbox và PlayStation.
- **RecompLauncher**, **SDL3** và **zstd** — tích hợp launcher Windows, cửa sổ/input và nén dữ liệu.

Xem thêm [lịch sử nghiên cứu và đóng góp](docs/README-history.md#contributors).
