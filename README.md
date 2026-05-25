# DirectX 11 Jump Platformer

> 엔진 없이 DirectX 11로 직접 구현한 2D 플랫포머입니다.

> ⚠️ 현재 개발 중인 프로젝트입니다. 일부 기능은 미구현 상태입니다.

![gameplay](https://github.com/user-attachments/assets/82fb6e0b-4cd5-48a5-b90a-d28e02f14292)

---

## 동기


이 프로젝트는 렌더링부터 물리, 입력, UI까지 외부 게임 엔진 없이 직접 구현하며 그 과정을 이해하기 위해 만들었습니다.

---

## DirectX 11 직접 구현

이 프로젝트의 핵심은 **그래픽스 API를 직접 다룬다**는 점입니다.

- **렌더링 파이프라인**: SwapChain, RenderTargetView, Viewport 직접 설정
- **HLSL 셰이더**: Vertex Shader / Pixel Shader를 직접 작성하고 런타임에 컴파일 (`D3DCompile`)
- **상수 버퍼**: World / Material / Camera 행렬을 GPU에 직접 업로드
- **알파 블렌딩**: BlendState를 직접 구성하여 반투명 UI 처리
- **WIC 텍스처 로딩**: Windows Imaging Component로 PNG를 디코딩해 GPU 텍스처로 변환
- **텍스처 캐시**: 동일 경로 중복 로딩 방지

게임 엔진이 내부에서 처리하는 것들을 직접 구현했습니다.

---

## 구현 내용

**물리**
- 중력, 지면/공중 가속도 분리
- 충전 점프 (Space 누르는 시간에 따라 점프 높이 결정)
- 플랫폼 타입별 이동 특성 (일반 / 얼음 / 통과형)

**아이템 시스템**
- 4종 고정 슬롯: Fly / PassThrough / Checkpoint / Shield
- 랜덤박스 룰렛: 연출 시작 시점에 결과를 미리 확정하고 애니메이션 재생
- 아이템 슬롯 HUD (남은 시간 게이지 포함)

**아키텍처**
- 컴포넌트 패턴 기반 게임 오브젝트 시스템
- 카메라 Lerp 추적

---

## 미구현 / 진행 중

- 피격 판정 장애물 및 Shield 충돌 처리
- 스테이지 맵 추가 및 플랫폼 배치 개선
- 배경 및 맵 이탈 방지
- 게임 진행 시간 표시
- 헤더/소스 파일 분리

---

## 빌드 방법

**요구 환경**
- Windows
- Visual Studio 2022
- Windows SDK (DirectX 11 포함)

**빌드**
1. `main.cpp`를 Visual Studio 프로젝트에 추가
2. 빌드 (링커 설정은 코드 내 `#pragma comment(lib, ...)`로 자동 처리됩니다)
3. 빌드 후 실행 파일과 같은 경로에 텍스처 PNG 배치  
   (없어도 폴백 단색으로 동작합니다)

---

## 조작키

| 키 | 동작 |
|----|------|
| `← / →` | 이동 |
| `Space` 누르기 | 점프 충전 |
| `Space` 떼기 | 점프 발사 |
| `1` / `2` / `3` / `4` | 아이템 슬롯 사용 |
| `C` | 체크포인트 설치 (개발용) |
| `R` | 체크포인트로 리셋 |
| `F` | 자유 비행 모드 (개발용) |
| `ESC` | 종료 |

---

## 아키텍처

```
GameLoop
├── World        (플레이어)
├── Platforms    (플랫폼 오브젝트)
├── Items        (월드 배치 아이템)
└── RandomBoxes  (랜덤박스)

GameObject
└── Component[]
    ├── MeshRenderer
    ├── PlayerController  ── PlayerItemState
    │                     └── RouletteState
    ├── PlatformComp
    ├── ItemComp / RandomBoxComp
    ├── JumpChargeBar
    ├── ItemSlotUI
    └── RouletteUI
```

---

## 기술 스택

- C++17 / Win32 API
- DirectX 11 (D3D11, HLSL)
- WIC (Windows Imaging Component)

---

## 텍스처 파일 목록

실행 파일과 같은 경로에 배치합니다. 없으면 폴백 단색으로 동작합니다.

```
player.png
ground1.png / ground2.png
ice1.png
passThrough1.png
item_randombox.png
slot_empty.png
slot_fly.png / slot_fly_active.png
slot_passthrough.png / slot_passthrough_active.png
slot_checkpoint.png / slot_checkpoint_used.png
slot_shield.png / slot_shield_active.png
```
