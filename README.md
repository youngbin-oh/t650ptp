# T650Ptp

Logitech T650 (Unifying 수신기)를 Windows 11 정식 **Precision Touchpad**로
사용하기 위한 UMDF2 HID 미니포트 드라이버.

## 구성

```
Logitech T650 ──RF──> Unifying 수신기 ──USB──> T650Ptp.dll (UMDF HID miniport)
                                                      │  hidclass → PTP HID
                                              Windows 11 터치패드 스택
```

- `driver/`  — 드라이버 소스 (device.c, hidpp.c, descriptor.h, util.c, log.c)
- `probe/`   — 프로토콜 프로브/검증 도구 (hidpp.py, capture.py, desc_check.py, feeder.py, verify.py)
- `service/` — `ptp_bridge.py`: 폴백 브릿지 (드라이버가 수신기 접근 불가 시)
- `build.ps1` — EWDK로 빌드+테스트서명 → `dist/`
- `install.ps1` — 인증서 신뢰 + 드라이버 패키지 설치 + root 장치 생성
- `uninstall.ps1` — 제거

## 사전 조건

- **Secure Boot 유지 가능** (검증됨). UMDF 드라이버라 커널 코드 무결성
  검사 대상이 아니며, 자체 서명 인증서를 Root+TrustedPublisher에 넣으면
  Secure Boot ON 상태에서도 패키지가 설치/로드된다.
- 단, 다른 머신에서 서명 오류가 나면 예외 경로: UEFI에서 Secure Boot OFF +
  `bcdedit /set testsigning on` + 재부팅 후 `install.ps1 -TestSigning`.

## 빌드 & 설치

```powershell
# 관리자 PowerShell
.\build.ps1            # EWDK ISO 마운트 → msbuild → inf2cat → signtool
.\install.ps1          # cert 신뢰 + pnputil + 장치노드 생성
```

## 검증

```powershell
python probe\verify.py        # 컬렉션 열거 (0x0D/0x05 PTP, 0x0D/0x0E cfg, 0xFF42 vendor)
python probe\feeder.py circle # 드라이버 통해 커서 원운동 주입 — T650 없이 경로 검증
python probe\feeder.py status # 드라이버 상태 feature 리포트
python probe\capture.py 10    # 실제 T650 raw 이벤트 덤프 (패드 터치하면서)
```

로그: `C:\ProgramData\T650Ptp\driver.log` (wudfhost 내부에서 기록).

## 현재 한계

- 테스트 서명 → 로컬 개발용. 배포용은 WHQL/attestation 서명 필요.
- PTP 인증 블롭(RID_PTPHQA)은 0으로 반환 — 기능은 동작, 인증 마크 없음.
- 수신기를 다른 앱(SetPoint/Logi Options)과 공유 시 동시 동작 미검증.
