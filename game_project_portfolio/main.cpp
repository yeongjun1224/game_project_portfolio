#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <directxmath.h>
#include <wincodec.h>

#include <vector>
#include <string>
#include <unordered_map>
#include <chrono>
#include <algorithm>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(linker, "/entry:WinMainCRTStartup /subsystem:console")

using namespace DirectX;

class GraphicsContext;
class GameObject;

static constexpr int SCREEN_W = 800;
static constexpr int SCREEN_H = 600;

// 물리 상수
static constexpr float GRAVITY = -18.0f;
static constexpr float JUMP_MAX = 9.0f;
static constexpr float JUMP_MIN = 3.0f;
static constexpr float JUMP_CHARGE = 1.5f;
static constexpr float MOVE_SPEED = 2.0f;
static constexpr float ICE_ACCEL = 3.0f;
static constexpr float ICE_DRAG = 0.5f;
static constexpr float AIR_ACCEL = 2.0f;
static constexpr float BRAKE_ACCEL = 10.0f;
static constexpr float FLY_SPEED = 8.0f;
static constexpr float GROUND_ACCEL = 10.0f;
static constexpr float GROUND_DECEL = 20.0f;

// 아이템 상수
static constexpr float ITEM_FLY_DURATION = 0.5f;
static constexpr float ITEM_PASSTHROUGH_DURATION = 5.0f;
static constexpr float ITEM_SHIELD_DURATION = 8.0f;
static constexpr float ITEM_PICKUP_RADIUS = 0.5f;

// 랜덤박스 룰렛 상수
static constexpr float ROULETTE_DURATION = 2.0f;
static constexpr float ROULETTE_INTERVAL_MIN = 0.05f;
static constexpr float ROULETTE_INTERVAL_MAX = 0.4f;

struct Vec2 { float x = 0, y = 0; };

struct Vertex
{
    XMFLOAT3 pos;
    XMFLOAT2 uv;
    XMFLOAT4 col;
};

struct CbWorld { XMMATRIX  matWorld; };
struct CbMaterial { XMFLOAT4  tintColor; int useTexture; XMFLOAT3 pad; };
struct CbCamera { XMFLOAT2  offset;    XMFLOAT2 viewSize; };

struct AABB
{
    float left, right, bottom, top;
    bool Overlaps(const AABB& o) const
    {
        return left < o.right && right > o.left &&
            bottom < o.top && top > o.bottom;
    }
};

enum class PlatformType { Normal, Ice, PassThrough };

// 슬롯 번호 고정: Fly=0, PassThrough=1, Checkpoint=2, Shield=3
enum class ItemType
{
    None = 0,
    Fly,
    PassThrough,
    Checkpoint,
    Shield
};

static int ItemTypeToSlot(ItemType t)
{
    switch (t)
    {
    case ItemType::Fly:         return 0;
    case ItemType::PassThrough: return 1;
    case ItemType::Checkpoint:  return 2;
    case ItemType::Shield:      return 3;
    default:                    return -1;
    }
}

struct ShaderSet
{
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11InputLayout* layout = nullptr;

    void Release()
    {
        if (vs) { vs->Release();     vs = nullptr; }
        if (ps) { ps->Release();     ps = nullptr; }
        if (layout) { layout->Release(); layout = nullptr; }
    }
};

class DeltaTime
{
    std::chrono::high_resolution_clock::time_point prev;
public:
    DeltaTime() { prev = std::chrono::high_resolution_clock::now(); }
    float Get()
    {
        auto  now = std::chrono::high_resolution_clock::now();
        float dt = std::chrono::duration<float>(now - prev).count();
        prev = now;
        return min(dt, 0.05f);
    }
};

class WindowContext
{
public:
    HWND hWnd = nullptr;
    int  Width = SCREEN_W, Height = SCREEN_H;

    bool Initialize(HINSTANCE hInst,
        LRESULT(CALLBACK* proc)(HWND, UINT, WPARAM, LPARAM))
    {
        WNDCLASSEX wc = { sizeof(WNDCLASSEX) };
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = proc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursor(NULL, IDC_ARROW);
        wc.lpszClassName = L"JumpGame";
        if (!RegisterClassEx(&wc)) return false;

        RECT rc = { 0, 0, Width, Height };
        AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
        hWnd = CreateWindow(L"JumpGame",
            L"Jump Game  [Space:Jump  Arrow:Move  1~4:Item  F:Fly  R:Reset  C:Checkpoint]",
            WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
            rc.right - rc.left, rc.bottom - rc.top,
            NULL, NULL, hInst, NULL);
        if (!hWnd) return false;
        ShowWindow(hWnd, SW_SHOW);
        return true;
    }
    ~WindowContext() { UnregisterClass(L"JumpGame", GetModuleHandle(NULL)); }
};

class GraphicsContext
{
public:
    ID3D11Device* Device = nullptr;
    ID3D11DeviceContext* Context = nullptr;
    IDXGISwapChain* SwapChain = nullptr;
    ID3D11RenderTargetView* RTV = nullptr;
    ID3D11SamplerState* Sampler = nullptr;

    bool Init(HWND hWnd, int w, int h)
    {
        DXGI_SWAP_CHAIN_DESC sd = {};
        sd.BufferCount = 1;
        sd.BufferDesc.Width = w;
        sd.BufferDesc.Height = h;
        sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.OutputWindow = hWnd;
        sd.SampleDesc.Count = 1;
        sd.Windowed = TRUE;

        HRESULT hr = D3D11CreateDeviceAndSwapChain(
            NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0,
            NULL, 0, D3D11_SDK_VERSION, &sd,
            &SwapChain, &Device, NULL, &Context);
        if (FAILED(hr)) return false;
        if (!CreateRTV()) return false;

        D3D11_SAMPLER_DESC smpDesc = {};
        smpDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
        smpDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
        smpDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
        smpDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
        Device->CreateSamplerState(&smpDesc, &Sampler);

        // 알파 블렌딩
        D3D11_BLEND_DESC bd = {};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        ID3D11BlendState* bs = nullptr;
        Device->CreateBlendState(&bd, &bs);
        float bf[4] = {};
        Context->OMSetBlendState(bs, bf, 0xFFFFFFFF);
        bs->Release();

        return true;
    }

    bool CreateRTV()
    {
        if (RTV) { RTV->Release(); RTV = nullptr; }
        ID3D11Texture2D* bb = nullptr;
        SwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
        HRESULT hr = Device->CreateRenderTargetView(bb, NULL, &RTV);
        bb->Release();
        return SUCCEEDED(hr);
    }

    ShaderSet CompileShaders(const char* src,
        D3D11_INPUT_ELEMENT_DESC* ied, UINT iedCount)
    {
        ShaderSet result;
        ID3DBlob* vsBlob = nullptr, * psBlob = nullptr, * err = nullptr;
        size_t    len = strlen(src);

        if (FAILED(D3DCompile(src, len, nullptr, nullptr, nullptr,
            "VS", "vs_5_0", 0, 0, &vsBlob, &err)))
        {
            if (err) { OutputDebugStringA((char*)err->GetBufferPointer()); err->Release(); }
            return result;
        }
        if (FAILED(D3DCompile(src, len, nullptr, nullptr, nullptr,
            "PS", "ps_5_0", 0, 0, &psBlob, &err)))
        {
            if (err) { OutputDebugStringA((char*)err->GetBufferPointer()); err->Release(); }
            if (vsBlob) vsBlob->Release();
            return result;
        }

        Device->CreateVertexShader(vsBlob->GetBufferPointer(),
            vsBlob->GetBufferSize(), nullptr, &result.vs);
        Device->CreatePixelShader(psBlob->GetBufferPointer(),
            psBlob->GetBufferSize(), nullptr, &result.ps);
        Device->CreateInputLayout(ied, iedCount,
            vsBlob->GetBufferPointer(),
            vsBlob->GetBufferSize(), &result.layout);
        vsBlob->Release(); psBlob->Release();
        return result;
    }

    ~GraphicsContext()
    {
        if (Sampler)   Sampler->Release();
        if (RTV)       RTV->Release();
        if (SwapChain) SwapChain->Release();
        if (Context)   Context->Release();
        if (Device)    Device->Release();
    }
};

// WIC로 PNG 로드
ID3D11ShaderResourceView* LoadTextureFromFile(GraphicsContext* gfx,
    const wchar_t* path)
{
    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;

    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
        CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return nullptr;

    if (FAILED(factory->CreateDecoderFromFilename(path, nullptr,
        GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder)))
    {
        printf("[Texture] 파일 열기 실패: %ls\n", path);
        factory->Release();
        return nullptr;
    }

    decoder->GetFrame(0, &frame);
    factory->CreateFormatConverter(&converter);
    converter->Initialize(frame, GUID_WICPixelFormat32bppRGBA,
        WICBitmapDitherTypeNone, nullptr,
        0.0, WICBitmapPaletteTypeCustom);

    UINT w = 0, h = 0;
    converter->GetSize(&w, &h);
    std::vector<BYTE> pixels(w * h * 4);
    converter->CopyPixels(nullptr, w * 4, (UINT)pixels.size(), pixels.data());

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w; td.Height = h;
    td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA sd = {};
    sd.pSysMem = pixels.data();
    sd.SysMemPitch = w * 4;

    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    gfx->Device->CreateTexture2D(&td, &sd, &tex);
    gfx->Device->CreateShaderResourceView(tex, nullptr, &srv);

    tex->Release(); converter->Release();
    frame->Release(); decoder->Release(); factory->Release();

    printf("[Texture] 로드 성공: %ls (%ux%u)\n", path, w, h);
    return srv;
}

// 동일 경로 중복 로딩 방지
class TextureCache
{
    GraphicsContext* gfx = nullptr;
    std::unordered_map<std::wstring, ID3D11ShaderResourceView*> cache;
public:
    void Init(GraphicsContext* g) { gfx = g; }

    ID3D11ShaderResourceView* Get(const wchar_t* path)
    {
        if (!path) return nullptr;
        std::wstring key(path);
        auto it = cache.find(key);
        if (it != cache.end()) return it->second;
        auto* srv = LoadTextureFromFile(gfx, path);
        cache[key] = srv;
        return srv;
    }

    ~TextureCache()
    {
        for (auto& pair : cache)
            if (pair.second) pair.second->Release();
    }
};

class Mesh
{
public:
    ID3D11Buffer* VB = nullptr;
    UINT          Count = 0;

    void Create(GraphicsContext* gfx, const std::vector<Vertex>& verts)
    {
        if (VB) { VB->Release(); VB = nullptr; }
        Count = (UINT)verts.size();

        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(Vertex) * Count;
        bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;

        D3D11_SUBRESOURCE_DATA sd = {};
        sd.pSysMem = verts.data();
        gfx->Device->CreateBuffer(&bd, &sd, &VB);
    }

    void CreateQuad(GraphicsContext* gfx,
        float lx, float by, float rx, float ty,
        XMFLOAT4 col = { 1,1,1,1 })
    {
        std::vector<Vertex> v =
        {
            { {lx, ty, 0}, {0,0}, col },
            { {rx, ty, 0}, {1,0}, col },
            { {lx, by, 0}, {0,1}, col },
            { {rx, ty, 0}, {1,0}, col },
            { {rx, by, 0}, {1,1}, col },
            { {lx, by, 0}, {0,1}, col },
        };
        Create(gfx, v);
    }

    ~Mesh() { if (VB) VB->Release(); }
};

class Material
{
public:
    ShaderSet Shaders;
    explicit Material(ShaderSet s) : Shaders(s) {}
    virtual ~Material() {}
    virtual void Bind(GraphicsContext* gfx) = 0;
};

class ColorMaterial : public Material
{
public:
    XMFLOAT4                  Color = { 1,1,1,1 };
    ID3D11Buffer* CB = nullptr;
    ID3D11ShaderResourceView* TexSRV = nullptr;

    ColorMaterial(ShaderSet s, XMFLOAT4 col, GraphicsContext* gfx)
        : Material(s), Color(col)
    {
        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(CbMaterial);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        gfx->Device->CreateBuffer(&bd, nullptr, &CB);
    }

    void SetTexture(ID3D11ShaderResourceView* srv)
    {
        TexSRV = srv;
        if (srv) Color = { 1,1,1,1 };
    }
    void SetColor(XMFLOAT4 col) { Color = col; }

    void Bind(GraphicsContext* gfx) override
    {
        gfx->Context->IASetInputLayout(Shaders.layout);
        gfx->Context->VSSetShader(Shaders.vs, nullptr, 0);
        gfx->Context->PSSetShader(Shaders.ps, nullptr, 0);

        CbMaterial cb = { Color, (TexSRV ? 1 : 0), {0,0,0} };
        gfx->Context->UpdateSubresource(CB, 0, nullptr, &cb, 0, 0);
        gfx->Context->PSSetConstantBuffers(1, 1, &CB);
        gfx->Context->PSSetShaderResources(0, 1, &TexSRV);
        gfx->Context->PSSetSamplers(0, 1, &gfx->Sampler);
    }

    ~ColorMaterial() override { if (CB) CB->Release(); }
};

class Component
{
public:
    GameObject* Owner = nullptr;
    bool        Started = false;

    virtual void Start(GraphicsContext* gfx) {}
    virtual void Input() {}
    virtual void Update(float dt) {}
    virtual void Render(GraphicsContext* gfx) {}
    virtual ~Component() {}
};

class GameObject
{
public:
    Vec2  Pos = { 0, 0 };
    float Rot = 0.0f;
    Vec2  Scale = { 1, 1 };
    bool  Active = true;

    std::vector<Component*> Components;

    GameObject(float x = 0, float y = 0) { Pos = { x, y }; }
    ~GameObject() { for (auto* c : Components) delete c; }

    void AddComponent(Component* c) { c->Owner = this; Components.push_back(c); }

    template<typename T>
    T* GetComponent()
    {
        for (auto* c : Components)
            if (auto* p = dynamic_cast<T*>(c)) return p;
        return nullptr;
    }

    void Input()
    {
        if (!Active) return;
        for (auto* c : Components) c->Input();
    }
    void Update(float dt, GraphicsContext* gfx)
    {
        if (!Active) return;
        for (auto* c : Components)
        {
            if (!c->Started) { c->Start(gfx); c->Started = true; }
            c->Update(dt);
        }
    }
    void Render(GraphicsContext* gfx)
    {
        if (!Active) return;
        for (auto* c : Components) c->Render(gfx);
    }
};

class MeshRenderer : public Component
{
public:
    Mesh* pMesh = nullptr;
    Material* pMat = nullptr;
    ID3D11Buffer* CB = nullptr;

    MeshRenderer(Mesh* mesh, Material* mat) : pMesh(mesh), pMat(mat) {}

    void Start(GraphicsContext* gfx) override
    {
        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(CbWorld);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        gfx->Device->CreateBuffer(&bd, nullptr, &CB);
    }

    void Render(GraphicsContext* gfx) override
    {
        if (!pMesh || !pMat || !CB) return;
        pMat->Bind(gfx);

        XMMATRIX world =
            XMMatrixScaling(Owner->Scale.x, Owner->Scale.y, 1.0f) *
            XMMatrixRotationZ(Owner->Rot) *
            XMMatrixTranslation(Owner->Pos.x, Owner->Pos.y, 0.0f);

        CbWorld cb = { XMMatrixTranspose(world) };
        gfx->Context->UpdateSubresource(CB, 0, nullptr, &cb, 0, 0);
        gfx->Context->VSSetConstantBuffers(0, 1, &CB);

        UINT stride = sizeof(Vertex), offset = 0;
        gfx->Context->IASetVertexBuffers(0, 1, &pMesh->VB, &stride, &offset);
        gfx->Context->Draw(pMesh->Count, 0);
    }

    ~MeshRenderer() override { if (CB) CB->Release(); }
};

class Camera
{
public:
    Vec2  Pos = { 0, 0 };
    float ViewW = 0;
    float ViewH = 0;
    ID3D11Buffer* CB = nullptr;

    void Init(GraphicsContext* gfx, int w, int h)
    {
        ViewW = (float)w; ViewH = (float)h;
        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(CbCamera);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        gfx->Device->CreateBuffer(&bd, nullptr, &CB);
    }

    void Follow(Vec2 target, float dt)
    {
        float s = 5.0f;
        Pos.x += (target.x - Pos.x) * s * dt;
        Pos.y += (target.y - Pos.y) * s * dt;
    }

    void Upload(GraphicsContext* gfx)
    {
        CbCamera cb = { {Pos.x, Pos.y}, {ViewW, ViewH} };
        gfx->Context->UpdateSubresource(CB, 0, nullptr, &cb, 0, 0);
        gfx->Context->VSSetConstantBuffers(2, 1, &CB);
    }

    Vec2 ScreenToWorld(int sx, int sy) const
    {
        float nx = (float)sx / ViewW * 2.0f - 1.0f;
        float ny = 1.0f - (float)sy / ViewH * 2.0f;
        float hw = ViewW / 200.0f, hh = ViewH / 200.0f;
        return { Pos.x + nx * hw, Pos.y + ny * hh };
    }

    ~Camera() { if (CB) CB->Release(); }
};

class PlatformComp : public Component
{
public:
    PlatformType Type;
    PlatformComp(PlatformType t) : Type(t) {}

    AABB GetAABB() const
    {
        float hw = Owner->Scale.x * 0.5f;
        float hh = Owner->Scale.y * 0.5f;
        return {
            Owner->Pos.x - hw, Owner->Pos.x + hw,
            Owner->Pos.y - hh, Owner->Pos.y + hh
        };
    }
};

// 랜덤박스를 밟았을 때 플레이어 머리 위에서 돌아가는 룰렛 상태
// 결과는 Start() 시점에 미리 결정되고, 연출이 끝난 후 아이템을 지급함
struct RouletteState
{
    bool  Active = false;
    float Timer = 0.0f;
    float FlipTimer = 0.0f;
    int   CurrentSlot = 0;
    int   ResultSlot = -1;
    bool  ShowResult = false;
    float ShowResultTimer = 0.0f;
    static constexpr float SHOW_RESULT_DURATION = 1.0f;

    static constexpr int ITEM_COUNT = 4;
    ItemType Items[ITEM_COUNT] = {
        ItemType::Fly,
        ItemType::PassThrough,
        ItemType::Checkpoint,
        ItemType::Shield
    };

    void Start()
    {
        Active = true;
        Timer = ROULETTE_DURATION;
        FlipTimer = ROULETTE_INTERVAL_MIN;
        CurrentSlot = rand() % ITEM_COUNT;
        ResultSlot = rand() % ITEM_COUNT;  // 결과 미리 확정
    }

    // 완료 시 true 반환 (아이템 지급 타이밍)
    bool Update(float dt)
    {
        if (!Active)
        {
            if (ShowResult)
            {
                ShowResultTimer -= dt;
                if (ShowResultTimer <= 0.0f)
                {
                    ShowResult = false;
                    ShowResultTimer = 0.0f;
                    return true;
                }
            }
            return false;
        }

        Timer -= dt;
        FlipTimer -= dt;

        if (FlipTimer <= 0.0f)
        {
            CurrentSlot = (CurrentSlot + 1) % ITEM_COUNT;
            // 진행될수록 전환 속도가 점점 느려짐
            float progress = 1.0f - max(0.0f, Timer / ROULETTE_DURATION);
            FlipTimer = ROULETTE_INTERVAL_MIN +
                (ROULETTE_INTERVAL_MAX - ROULETTE_INTERVAL_MIN) * progress;
        }

        if (Timer <= 0.0f)
        {
            CurrentSlot = ResultSlot;
            Active = false;
            ShowResult = true;
            ShowResultTimer = SHOW_RESULT_DURATION;
        }
        return false;
    }

    ItemType GetCurrent() const { return Items[CurrentSlot]; }
    ItemType GetResult()  const { return Items[ResultSlot]; }

    // 결과 확정 시 pulse 효과용 스케일 계산
    float ShowResultScale() const
    {
        float t = 1.0f - ShowResultTimer / SHOW_RESULT_DURATION;
        return 1.0f + 0.5f * sinf(t * 3.14159f);
    }
};

struct PlayerController;

// 슬롯 번호 고정: [0]=Fly  [1]=PassThrough  [2]=Checkpoint  [3]=Shield
// Checkpoint는 1회 소진 후 재획득 시 초기화
struct PlayerItemState
{
    static constexpr int SLOT_COUNT = 4;

    bool HasItem[SLOT_COUNT] = { false, false, false, false };

    bool  FlyActive = false;
    float FlyTimer = 0.0f;

    bool  PassThroughActive = false;
    float PassThroughTimer = 0.0f;

    bool  CheckpointUsed = false;

    bool  ShieldActive = false;
    float ShieldTimer = 0.0f;

    bool Has(int slot) const
    {
        if (slot < 0 || slot >= SLOT_COUNT) return false;
        return HasItem[slot];
    }

    bool TryAdd(ItemType type)
    {
        int slot = ItemTypeToSlot(type);
        if (slot < 0) return false;
        if (HasItem[slot]) return false;
        HasItem[slot] = true;
        if (type == ItemType::Checkpoint) CheckpointUsed = false;
        return true;
    }

    void Use(int slot, PlayerController* pc);
    void Update(float dt, PlayerController* pc);
};

class PlayerController : public Component
{
public:
    std::vector<GameObject*>* Platforms = nullptr;
    PlayerItemState* ItemState = nullptr;

    Vec2  Vel = { 0, 0 };
    bool  OnGround = false;
    float HalfW = 0.3f;
    float HalfH = 0.3f;

    bool  SpaceHeld = false;
    float JumpCharge = 0.0f;
    bool  JumpedThisPress = false;

    float MoveInput = 0.0f;
    bool  OnIce = false;

    bool  FlyMode = false;
    Vec2  Checkpoint = { 0, 0.5f };

    bool PrevF = false, PrevR = false, PrevC = false;
    bool CanReset = true;
    bool PrevItemKey[PlayerItemState::SLOT_COUNT] = {};
    RouletteState Roulette;

    void Input() override
    {
        bool spaceNow = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
        bool fNow = (GetAsyncKeyState('F') & 0x8000) != 0;
        bool rNow = (GetAsyncKeyState('R') & 0x8000) != 0;
        bool cNow = (GetAsyncKeyState('C') & 0x8000) != 0;

        SpaceHeld = spaceNow;
        MoveInput = 0.0f;
        if (GetAsyncKeyState(VK_LEFT) & 0x8000) MoveInput -= 1.0f;
        if (GetAsyncKeyState(VK_RIGHT) & 0x8000) MoveInput += 1.0f;

        if (fNow && !PrevF)
        {
            FlyMode = !FlyMode; Vel = { 0, 0 };
            printf("[Dev] FlyMode: %s\n", FlyMode ? "ON" : "OFF");
        }
        if (rNow && !PrevR && CanReset)
        {
            Owner->Pos = Checkpoint; Vel = { 0, 0 };
            CanReset = false;
            if (ItemState)
            {
                ItemState->HasItem[2] = false;
                ItemState->CheckpointUsed = false;
            }
            printf("[Dev] Reset (%.2f, %.2f)\n", Checkpoint.x, Checkpoint.y);
        }
        if (cNow && !PrevC)
        {
            Checkpoint = Owner->Pos;
            CanReset = true;
            printf("[Dev] Checkpoint 설치 (%.2f, %.2f)\n", Checkpoint.x, Checkpoint.y);
        }

        if (ItemState)
        {
            for (int i = 0; i < PlayerItemState::SLOT_COUNT; ++i)
            {
                bool keyNow = (GetAsyncKeyState(0x31 + i) & 0x8000) != 0;
                if (keyNow && !PrevItemKey[i])
                    ItemState->Use(i, this);
                PrevItemKey[i] = keyNow;
            }
        }

        PrevF = fNow; PrevR = rNow; PrevC = cNow;
    }

    void Update(float dt) override
    {
        if (ItemState) ItemState->Update(dt, this);

        if (Roulette.Active || Roulette.ShowResult)
        {
            bool done = Roulette.Update(dt);
            if (done && ItemState)
            {
                ItemType result = Roulette.GetResult();
                if (!ItemState->TryAdd(result))
                    printf("[RandomBox] 버림 (type=%d)\n", (int)result);
                else
                    printf("[RandomBox] 확정: type=%d\n", (int)result);
            }
        }

        if (FlyMode) { UpdateFly(dt); return; }

        Vel.y += GRAVITY * dt;
        UpdateMovement(dt);
        UpdateJump(dt);

        Owner->Pos.x += Vel.x * dt;
        Owner->Pos.y += Vel.y * dt;

        ResolveAllCollisions();
    }

private:
    // 수평 이동
    // 충전 중일 때는 타입 무관하게 이동을 막고, 이외엔 지면 타입별로 분기
    void UpdateMovement(float dt)
    {
        if (SpaceHeld && OnGround)
        {
            if (OnIce) Vel.x *= (1.0f - ICE_DRAG * dt);
            else       Vel.x += (0.0f - Vel.x) * BRAKE_ACCEL * dt;
            return;
        }

        if (OnIce)
        {
            if (MoveInput != 0.0f)
            {
                Vel.x += MoveInput * ICE_ACCEL * dt;
                Vel.x = max(-MOVE_SPEED, min(MOVE_SPEED, Vel.x));
            }
            else Vel.x *= (1.0f - ICE_DRAG * dt);
        }
        else if (OnGround)
        {
            if (MoveInput != 0.0f)
            {
                Vel.x += MoveInput * GROUND_ACCEL * dt;
                Vel.x = max(-MOVE_SPEED, min(MOVE_SPEED, Vel.x));
            }
            else
            {
                float decel = GROUND_DECEL * dt;
                if (Vel.x > 0) Vel.x = max(0.0f, Vel.x - decel);
                else           Vel.x = min(0.0f, Vel.x + decel);
            }
        }
    }

    void UpdateJump(float dt)
    {
        if (!OnGround)
        {
            if (!SpaceHeld) JumpedThisPress = false;
            return;
        }

        if (SpaceHeld && !JumpedThisPress)
            JumpCharge = min(JumpCharge + JUMP_CHARGE * dt, 1.0f);
        else if (!SpaceHeld && JumpCharge > 0.0f)
        {
            float speed = JUMP_MIN + (JUMP_MAX - JUMP_MIN) * JumpCharge;
            Vel.y = speed;
            Vel.x = MoveInput * MOVE_SPEED;
            JumpCharge = 0.0f;
            JumpedThisPress = true;
            OnGround = false;
        }

        if (!SpaceHeld && OnGround) JumpedThisPress = false;
    }

    void ResolveAllCollisions()
    {
        OnGround = false;
        OnIce = false;
        if (!Platforms) return;
        for (auto* go : *Platforms)
        {
            auto* plat = go->GetComponent<PlatformComp>();
            if (plat) ResolveCollision(plat);
        }
    }

    void ResolveCollision(PlatformComp* plat)
    {
        // TODO: Shield 발동 중 충돌 무시 구현 예정
        //if (ItemState && ItemState->ShieldActive) return;

        // PassThrough 아이템 발동 중에는 모든 플랫폼을 통과형으로 처리
        if (ItemState && ItemState->PassThroughActive)
        {
            AABB player = GetAABB();
            AABB platform = plat->GetAABB();
            if (!player.Overlaps(platform)) return;
            float prevBottom = Owner->Pos.y - HalfH - Vel.y * 0.016f;
            if (prevBottom >= platform.top - 0.01f && Vel.y <= 0.0f)
            {
                Owner->Pos.y = platform.top + HalfH;
                Vel.y = 0;
                OnGround = true;
            }
            return;
        }

        AABB player = GetAABB();
        AABB platform = plat->GetAABB();
        if (!player.Overlaps(platform)) return;

        float oL = player.right - platform.left;
        float oR = platform.right - player.left;
        float oB = player.top - platform.bottom;
        float oT = platform.top - player.bottom;

        // PassThrough 플랫폼: 위에서 아래로 내려올 때만 착지
        if (plat->Type == PlatformType::PassThrough)
        {
            float prevBottom = Owner->Pos.y - HalfH - Vel.y * 0.016f;
            if (prevBottom >= platform.top - 0.01f && Vel.y <= 0.0f)
            {
                Owner->Pos.y = platform.top + HalfH;
                Vel.y = 0;
                OnGround = true;
            }
            return;
        }

        // 최소 침투 깊이 방향으로 보정
        float minO = min(min(oL, oR), min(oB, oT));
        if (minO == oT) { Owner->Pos.y = platform.top + HalfH; if (Vel.y < 0) Vel.y = 0; OnGround = true; if (plat->Type == PlatformType::Ice) OnIce = true; }
        else if (minO == oB) { Owner->Pos.y = platform.bottom - HalfH; if (Vel.y > 0) Vel.y = 0; }
        else if (minO == oL) { Owner->Pos.x = platform.left - HalfW; Vel.x = 0; }
        else { Owner->Pos.x = platform.right + HalfW; Vel.x = 0; }
    }

    void UpdateFly(float dt)
    {
        Vec2 dir = { 0, 0 };
        if (GetAsyncKeyState(VK_LEFT) & 0x8000) dir.x -= 1.0f;
        if (GetAsyncKeyState(VK_RIGHT) & 0x8000) dir.x += 1.0f;
        if (GetAsyncKeyState(VK_UP) & 0x8000) dir.y += 1.0f;
        if (GetAsyncKeyState(VK_DOWN) & 0x8000) dir.y -= 1.0f;
        Owner->Pos.x += dir.x * FLY_SPEED * dt;
        Owner->Pos.y += dir.y * FLY_SPEED * dt;
        Vel = { 0, 0 };
    }

    AABB GetAABB() const
    {
        return {
            Owner->Pos.x - HalfW, Owner->Pos.x + HalfW,
            Owner->Pos.y - HalfH, Owner->Pos.y + HalfH
        };
    }
};

inline void PlayerItemState::Use(int slot, PlayerController* pc)
{
    if (slot < 0 || slot >= SLOT_COUNT) return;
    if (!HasItem[slot]) return;

    switch (slot)
    {
    case 0: // Fly
        FlyActive = true;
        FlyTimer = ITEM_FLY_DURATION;
        pc->FlyMode = true;
        pc->Vel = { 0, 0 };
        HasItem[slot] = false;
        printf("[Item] Fly 발동 %.1fs\n", ITEM_FLY_DURATION);
        break;

    case 1: // PassThrough
        PassThroughActive = true;
        PassThroughTimer = ITEM_PASSTHROUGH_DURATION;
        HasItem[slot] = false;
        printf("[Item] PassThrough 발동 %.1fs\n", ITEM_PASSTHROUGH_DURATION);
        break;

    case 2: // Checkpoint — 1회 소진, C키와 동일
        if (!CheckpointUsed)
        {
            pc->Checkpoint = pc->Owner->Pos;
            pc->CanReset = true;
            CheckpointUsed = true;
            printf("[Item] Checkpoint 설치 (%.2f, %.2f)\n",
                pc->Checkpoint.x, pc->Checkpoint.y);
        }
        break;

    case 3: // Shield
        ShieldActive = true;
        ShieldTimer = ITEM_SHIELD_DURATION;
        HasItem[slot] = false;
        printf("[Item] Shield 발동 %.1fs\n", ITEM_SHIELD_DURATION);
        break;
    }
}

inline void PlayerItemState::Update(float dt, PlayerController* pc)
{
    if (FlyActive)
    {
        FlyTimer -= dt;
        if (FlyTimer <= 0.0f)
        {
            FlyActive = false;
            FlyTimer = 0.0f;
            pc->FlyMode = false;
            pc->Vel = { 0, 0 };
            printf("[Item] Fly 종료\n");
        }
    }

    if (PassThroughActive)
    {
        PassThroughTimer -= dt;
        if (PassThroughTimer <= 0.0f)
        {
            PassThroughActive = false;
            PassThroughTimer = 0.0f;
            printf("[Item] PassThrough 종료\n");
        }
    }

    if (ShieldActive)
    {
        ShieldTimer -= dt;
        if (ShieldTimer <= 0.0f)
        {
            ShieldActive = false;
            ShieldTimer = 0.0f;
            printf("[Item] Shield 종료\n");
        }
    }
}

// 점프 충전량을 플레이어 위에 게이지로 표시
class JumpChargeBar : public Component
{
    Mesh* pMesh = nullptr;
    Material* pMat = nullptr;
    ID3D11Buffer* CB = nullptr;
public:
    JumpChargeBar(Mesh* m, Material* mat) : pMesh(m), pMat(mat) {}

    void Start(GraphicsContext* gfx) override
    {
        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(CbWorld);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        gfx->Device->CreateBuffer(&bd, nullptr, &CB);
    }

    void Render(GraphicsContext* gfx) override
    {
        auto* pc = Owner->GetComponent<PlayerController>();
        if (!pc || pc->FlyMode || !pc->OnGround || pc->JumpCharge <= 0.0f) return;

        pMat->Bind(gfx);

        XMMATRIX world =
            XMMatrixScaling(pc->JumpCharge * 0.6f, 0.05f, 1.0f) *
            XMMatrixTranslation(Owner->Pos.x - 0.3f, Owner->Pos.y + 0.45f, 0.0f);

        CbWorld cb = { XMMatrixTranspose(world) };
        gfx->Context->UpdateSubresource(CB, 0, nullptr, &cb, 0, 0);
        gfx->Context->VSSetConstantBuffers(0, 1, &CB);

        UINT stride = sizeof(Vertex), offset = 0;
        gfx->Context->IASetVertexBuffers(0, 1, &pMesh->VB, &stride, &offset);
        gfx->Context->Draw(pMesh->Count, 0);
    }

    ~JumpChargeBar() override { if (CB) CB->Release(); }
};

class ItemComp : public Component
{
public:
    ItemType         Type = ItemType::None;
    bool             Picked = false;
    GameObject* Player = nullptr;
    PlayerItemState* ItemState = nullptr;

    ItemComp(ItemType t) : Type(t) {}

    void Update(float dt) override
    {
        if (Picked || !Player || !ItemState) return;

        float dx = Owner->Pos.x - Player->Pos.x;
        float dy = Owner->Pos.y - Player->Pos.y;
        float dist = sqrtf(dx * dx + dy * dy);

        if (dist < ITEM_PICKUP_RADIUS)
        {
            if (ItemState->TryAdd(Type))
            {
                Picked = true;
                Owner->Active = false;
                printf("[Item] 획득: type=%d\n", (int)Type);
            }
            else printf("[Item] 슬롯 이미 보유 중\n");
        }
    }
};

// 화면 좌하단 4슬롯 HUD
// 발동 중인 슬롯 아래에 남은 시간 게이지를 표시
class ItemSlotUI : public Component
{
public:
    PlayerItemState* ItemState = nullptr;
    Mesh* pQuad = nullptr;
    Camera* pCam = nullptr;
    ID3D11Buffer* CB = nullptr;

    ColorMaterial* MatEmpty = nullptr;
    ColorMaterial* MatIcon[PlayerItemState::SLOT_COUNT] = {};
    ColorMaterial* MatActive[PlayerItemState::SLOT_COUNT] = {};
    ColorMaterial* MatCpUsed = nullptr;

    float SlotSize = 0.45f;
    float SlotGap = 0.08f;
    float MarginL = -3.6f;
    float MarginB = -2.6f;

    float GaugeH = 0.07f;
    float GaugeGap = 0.04f;

    void Start(GraphicsContext* gfx) override
    {
        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(CbWorld);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        gfx->Device->CreateBuffer(&bd, nullptr, &CB);
    }

    Vec2 SlotCenter(int idx) const
    {
        float startX = pCam->Pos.x + MarginL;
        float startY = pCam->Pos.y + MarginB;
        return {
            startX + idx * (SlotSize + SlotGap) + SlotSize * 0.5f,
            startY + SlotSize * 0.5f
        };
    }

    void Render(GraphicsContext* gfx) override
    {
        if (!ItemState || !pQuad || !CB || !pCam) return;

        for (int i = 0; i < PlayerItemState::SLOT_COUNT; ++i)
        {
            Vec2  c = SlotCenter(i);
            bool  isActive = false;
            float timer = 0.0f;
            float maxTime = 1.0f;

            if (i == 0) { isActive = ItemState->FlyActive;        timer = ItemState->FlyTimer;         maxTime = ITEM_FLY_DURATION; }
            if (i == 1) { isActive = ItemState->PassThroughActive; timer = ItemState->PassThroughTimer; maxTime = ITEM_PASSTHROUGH_DURATION; }
            if (i == 3) { isActive = ItemState->ShieldActive;      timer = ItemState->ShieldTimer;      maxTime = ITEM_SHIELD_DURATION; }

            ColorMaterial* mat = MatEmpty;
            if (isActive && MatActive[i])                              mat = MatActive[i];
            else if (i == 2 && ItemState->CheckpointUsed && MatCpUsed)     mat = MatCpUsed;
            else if (ItemState->Has(i) && MatIcon[i])                       mat = MatIcon[i];

            DrawQuad(gfx, mat, c, SlotSize, SlotSize);

            if (isActive && timer > 0.0f)
            {
                float ratio = timer / maxTime;
                float gaugeW = SlotSize * ratio;
                float gaugeX = c.x - SlotSize * 0.5f + gaugeW * 0.5f;
                float gaugeY = c.y - SlotSize * 0.5f - GaugeGap - GaugeH * 0.5f;

                DrawQuad(gfx, MatEmpty, { c.x, gaugeY }, SlotSize, GaugeH);
                if (MatIcon[i])
                    DrawQuad(gfx, MatIcon[i], { gaugeX, gaugeY }, gaugeW, GaugeH);
            }
        }
    }

private:
    void DrawQuad(GraphicsContext* gfx, ColorMaterial* mat,
        Vec2 center, float w, float h)
    {
        if (!mat) return;
        mat->Bind(gfx);

        XMMATRIX world =
            XMMatrixScaling(w, h, 1.0f) *
            XMMatrixTranslation(center.x, center.y, 0.0f);

        CbWorld cb = { XMMatrixTranspose(world) };
        gfx->Context->UpdateSubresource(CB, 0, nullptr, &cb, 0, 0);
        gfx->Context->VSSetConstantBuffers(0, 1, &CB);

        UINT stride = sizeof(Vertex), offset = 0;
        gfx->Context->IASetVertexBuffers(0, 1, &pQuad->VB, &stride, &offset);
        gfx->Context->Draw(pQuad->Count, 0);
    }
};

// 룰렛 진행 중 플레이어 머리 위에 아이템 아이콘 표시
// 결과 확정 시 pulse 애니메이션 재생
class RouletteUI : public Component
{
public:
    ColorMaterial* MatIcon[RouletteState::ITEM_COUNT] = {};
    Mesh* pQuad = nullptr;
    ID3D11Buffer* CB = nullptr;

    float IconSize = 0.5f;
    float OffsetY = 0.6f;

    void Start(GraphicsContext* gfx) override
    {
        D3D11_BUFFER_DESC bd = {};
        bd.Usage = D3D11_USAGE_DEFAULT;
        bd.ByteWidth = sizeof(CbWorld);
        bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        gfx->Device->CreateBuffer(&bd, nullptr, &CB);
    }

    void Render(GraphicsContext* gfx) override
    {
        auto* pc = Owner->GetComponent<PlayerController>();

        bool isRoulette = pc->Roulette.Active;
        bool isShowResult = pc->Roulette.ShowResult;
        if (!isRoulette && !isShowResult) return;

        int   idx = pc->Roulette.CurrentSlot;
        float scaleMulti = isShowResult ? pc->Roulette.ShowResultScale() : 1.0f;
        auto* mat = MatIcon[idx];
        if (!mat || !pQuad || !CB) return;

        mat->Bind(gfx);

        float px = Owner->Pos.x;
        float py = Owner->Pos.y + Owner->Scale.y * 0.5f + OffsetY;
        float size = IconSize * scaleMulti;

        XMMATRIX world =
            XMMatrixScaling(size, size, 1.0f) *
            XMMatrixTranslation(px, py, 0.0f);

        CbWorld cb = { XMMatrixTranspose(world) };
        gfx->Context->UpdateSubresource(CB, 0, nullptr, &cb, 0, 0);
        gfx->Context->VSSetConstantBuffers(0, 1, &CB);

        UINT stride = sizeof(Vertex), offset = 0;
        gfx->Context->IASetVertexBuffers(0, 1, &pQuad->VB, &stride, &offset);
        gfx->Context->Draw(pQuad->Count, 0);
    }

    ~RouletteUI() override { if (CB) CB->Release(); }
};

// 닿으면 즉시 사라지고 룰렛을 시작하는 월드 배치 오브젝트
class RandomBoxComp : public Component
{
public:
    bool              Picked = false;
    GameObject* Player = nullptr;
    PlayerController* PC = nullptr;

    void Update(float dt) override
    {
        if (Picked || !Player || !PC) return;

        float dx = Owner->Pos.x - Player->Pos.x;
        float dy = Owner->Pos.y - Player->Pos.y;
        float dist = sqrtf(dx * dx + dy * dy);

        if (dist < ITEM_PICKUP_RADIUS)
        {
            Picked = true;
            Owner->Active = false;
            PC->Roulette.Start();
            printf("[RandomBox] 룰렛 시작\n");
        }
    }
};

class GameLoop
{
public:
    WindowContext            Win;
    GraphicsContext          Gfx;
    DeltaTime                Timer;
    Camera                   Cam;
    TextureCache             TexCache;
    bool                     Running = true;

    std::vector<GameObject*> World;
    std::vector<GameObject*> Platforms;
    std::vector<GameObject*> Items;
    std::vector<GameObject*> RandomBoxes;

    PlayerItemState          ItemStateData;

    ShaderSet      DefaultShaders;
    Mesh* QuadMesh = nullptr;
    Mesh* BarMesh = nullptr;

    ColorMaterial* MatPlayer = nullptr;
    ColorMaterial* MatChargeBar = nullptr;

    ColorMaterial* MatSlotEmpty = nullptr;
    ColorMaterial* MatSlotIcon[PlayerItemState::SLOT_COUNT] = {};
    ColorMaterial* MatSlotActive[PlayerItemState::SLOT_COUNT] = {};
    ColorMaterial* MatSlotCpUsed = nullptr;

    std::vector<Material*> OwnedMaterials;

    bool MousePressed = false;

    GameLoop() { printf("[Engine] GameLoop Created.\n"); }
    ~GameLoop()
    {
        for (auto* go : World)       delete go;
        for (auto* go : Platforms)   delete go;
        for (auto* go : Items)       delete go;
        for (auto* go : RandomBoxes) delete go;
        for (auto* m : OwnedMaterials) delete m;

        delete MatSlotEmpty;
        delete MatSlotCpUsed;
        for (int i = 0; i < PlayerItemState::SLOT_COUNT; ++i)
        {
            delete MatSlotIcon[i];
            delete MatSlotActive[i];
        }

        CoUninitialize();
        delete MatPlayer;
        delete MatChargeBar;
        delete QuadMesh;
        delete BarMesh;
        DefaultShaders.Release();
        printf("[Engine] All resources released.\n");
    }

    bool Initialize(HINSTANCE hInst,
        LRESULT(CALLBACK* proc)(HWND, UINT, WPARAM, LPARAM))
    {
        if (!Win.Initialize(hInst, proc))             return false;
        if (!Gfx.Init(Win.hWnd, SCREEN_W, SCREEN_H)) return false;

        Cam.Init(&Gfx, SCREEN_W, SCREEN_H);
        CoInitialize(nullptr);
        TexCache.Init(&Gfx);

        const char* shaderSrc = R"(
            cbuffer cbWorld    : register(b0) { matrix matWorld; };
            cbuffer cbMaterial : register(b1) { float4 tintColor; int useTexture; float3 pad; };
            cbuffer cbCamera   : register(b2) { float2 camOffset; float2 viewSize; };
            Texture2D    gTex    : register(t0);
            SamplerState gSampler: register(s0);

            struct VS_IN { float3 pos:POSITION; float2 uv:TEXCOORD; float4 col:COLOR; };
            struct PS_IN { float4 pos:SV_POSITION; float2 uv:TEXCOORD; float4 col:COLOR; };

            PS_IN VS(VS_IN i)
            {
                PS_IN o;
                float4 w = mul(float4(i.pos, 1.0f), matWorld);
                o.pos = float4(
                    (w.x - camOffset.x) / (viewSize.x / 200.0f),
                    (w.y - camOffset.y) / (viewSize.y / 200.0f),
                    0.0f, 1.0f);
                o.uv  = i.uv;
                o.col = i.col;
                return o;
            }
            float4 PS(PS_IN i) : SV_Target
            {
                if (useTexture) return gTex.Sample(gSampler, i.uv) * tintColor;
                return tintColor;
            }
        )";

        D3D11_INPUT_ELEMENT_DESC ied[] =
        {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        };
        DefaultShaders = Gfx.CompileShaders(shaderSrc, ied, 3);

        QuadMesh = new Mesh();
        QuadMesh->CreateQuad(&Gfx, -0.5f, -0.5f, 0.5f, 0.5f);

        BarMesh = new Mesh();
        BarMesh->CreateQuad(&Gfx, 0.0f, 0.0f, 1.0f, 1.0f);

        MatPlayer = new ColorMaterial(DefaultShaders, { 0.3f, 0.6f, 1.0f, 1.0f }, &Gfx);
        MatChargeBar = new ColorMaterial(DefaultShaders, { 1.0f, 0.9f, 0.0f, 1.0f }, &Gfx);

        auto* playerTex = TexCache.Get(L"player.png");
        if (playerTex) MatPlayer->SetTexture(playerTex);

        BuildSlotMaterials();
        BuildMap();
        BuildItems();
        BuildRandomBoxes();
        BuildPlayer();

        // BuildPlayer 이후 플레이어 오브젝트 주입
        if (!World.empty())
        {
            auto* player = World[0];
            for (auto* go : Items)
            {
                auto* ic = go->GetComponent<ItemComp>();
                if (ic) ic->Player = player;
            }

            auto* pc = player->GetComponent<PlayerController>();
            for (auto* go : RandomBoxes)
            {
                auto* rb = go->GetComponent<RandomBoxComp>();
                if (rb) { rb->Player = player; rb->PC = pc; }
            }
        }

        printf("[Engine] Ready.\n");
        printf("  Arrow L/R    : Move\n");
        printf("  Space        : Jump (hold=charge, release=launch)\n");
        printf("  1~4          : Use Item\n");
        printf("  F : DevFly   R : Reset   C : Set Checkpoint   ESC : Quit\n");
        printf("  LClick : Print world coord\n");
        return true;
    }

    void BuildSlotMaterials()
    {
        MatSlotEmpty = new ColorMaterial(DefaultShaders, { 0.2f, 0.2f, 0.2f, 0.75f }, &Gfx);
        auto* srvEmpty = TexCache.Get(L"slot_empty.png");
        if (srvEmpty) MatSlotEmpty->SetTexture(srvEmpty);

        MatSlotCpUsed = new ColorMaterial(DefaultShaders, { 0.35f, 0.35f, 0.35f, 0.75f }, &Gfx);
        auto* srvCpUsed = TexCache.Get(L"slot_checkpoint_used.png");
        if (srvCpUsed) MatSlotCpUsed->SetTexture(srvCpUsed);

        const XMFLOAT4 iconFallback[PlayerItemState::SLOT_COUNT] = {
            { 0.3f, 0.8f, 1.0f, 1.0f },
            { 0.4f, 1.0f, 0.5f, 1.0f },
            { 1.0f, 0.9f, 0.2f, 1.0f },
            { 1.0f, 0.3f, 0.3f, 1.0f },
        };
        const wchar_t* iconTex[PlayerItemState::SLOT_COUNT] = {
            L"slot_fly.png",
            L"slot_passthrough.png",
            L"slot_checkpoint.png",
            L"slot_shield.png",
        };

        const XMFLOAT4 activeFallback[PlayerItemState::SLOT_COUNT] = {
            { 0.6f, 1.0f, 1.0f, 1.0f },
            { 0.7f, 1.0f, 0.8f, 1.0f },
            { 1.0f, 1.0f, 0.6f, 1.0f },
            { 1.0f, 0.6f, 0.6f, 1.0f },
        };
        const wchar_t* activeTex[PlayerItemState::SLOT_COUNT] = {
            L"slot_fly_active.png",
            L"slot_passthrough_active.png",
            nullptr,   // Checkpoint는 발동 상태 없음
            L"slot_shield_active.png",
        };

        for (int i = 0; i < PlayerItemState::SLOT_COUNT; ++i)
        {
            MatSlotIcon[i] = new ColorMaterial(DefaultShaders, iconFallback[i], &Gfx);
            MatSlotActive[i] = new ColorMaterial(DefaultShaders, activeFallback[i], &Gfx);

            auto* srvIcon = TexCache.Get(iconTex[i]);
            if (srvIcon)   MatSlotIcon[i]->SetTexture(srvIcon);

            auto* srvActive = TexCache.Get(activeTex[i]);
            if (srvActive) MatSlotActive[i]->SetTexture(srvActive);
        }
    }

    void BuildMap()
    {
        AddPlatform(PlatformType::Normal, -5.0f, -3.0f, 5.0f, 0.0f, L"ground2.png");

        AddPlatform(PlatformType::Normal, -3.0f, 1.5f, 0.0f, 1.8f, L"ground1.png");
        AddPlatform(PlatformType::Ice, 1.0f, 1.5f, 3.5f, 1.8f, L"ice1.png");
        AddPlatform(PlatformType::Normal, -1.0f, 3.5f, 2.0f, 3.8f, L"ground1.png");

        AddPlatform(PlatformType::Normal, -4.0f, 5.0f, -1.5f, 5.3f, L"ground1.png");
        AddPlatform(PlatformType::Ice, 0.0f, 5.5f, 3.0f, 5.8f, L"ice1.png");
        AddPlatform(PlatformType::PassThrough, -2.0f, 7.0f, 0.5f, 7.2f, L"passThrough1.png");
        AddPlatform(PlatformType::Normal, 1.5f, 7.0f, 4.0f, 7.3f, L"ground1.png");

        AddPlatform(PlatformType::Normal, -3.5f, 9.0f, -2.0f, 9.2f);
        AddPlatform(PlatformType::Ice, -0.5f, 9.5f, 1.5f, 9.7f, L"ice1.png");
        AddPlatform(PlatformType::Normal, 2.5f, 10.0f, 4.5f, 10.2f, L"ground1.png");
        AddPlatform(PlatformType::PassThrough, -1.0f, 11.5f, 1.5f, 11.7f);

        AddPlatform(PlatformType::Normal, -4.0f, 13.0f, -1.0f, 13.3f);
        AddPlatform(PlatformType::Ice, 0.5f, 13.5f, 3.5f, 13.8f, L"ice1.png");
        AddPlatform(PlatformType::Normal, -2.0f, 15.5f, 2.0f, 15.8f);

        AddPlatform(PlatformType::Normal, -1.5f, 17.5f, 1.5f, 17.8f);
    }

    void AddPlatform(PlatformType type,
        float lx, float by, float rx, float ty,
        const wchar_t* texPath = nullptr)
    {
        float w = rx - lx, h = ty - by;
        float cx = (lx + rx) * 0.5f, cy = (by + ty) * 0.5f;

        XMFLOAT4 color = { 1,1,1,1 };
        switch (type)
        {
        case PlatformType::Normal:      color = { 0.5f, 0.4f, 0.3f, 1.0f }; break;
        case PlatformType::Ice:         color = { 0.6f, 0.9f, 1.0f, 1.0f }; break;
        case PlatformType::PassThrough: color = { 0.4f, 0.8f, 0.4f, 1.0f }; break;
        }

        auto* mat = new ColorMaterial(DefaultShaders, color, &Gfx);
        OwnedMaterials.push_back(mat);
        auto* srv = TexCache.Get(texPath);
        if (srv) mat->SetTexture(srv);

        auto* go = new GameObject(cx, cy);
        go->Scale = { w, h };
        go->AddComponent(new MeshRenderer(QuadMesh, mat));
        go->AddComponent(new PlatformComp(type));
        Platforms.push_back(go);
    }

    void BuildItems()
    {
        AddItem(ItemType::Fly, -2.0f, 2.5f, L"slot_fly.png");
        AddItem(ItemType::PassThrough, 2.0f, 4.5f, L"slot_passthrough.png");
        AddItem(ItemType::Checkpoint, -3.0f, 6.0f, L"slot_checkpoint.png");
        AddItem(ItemType::Shield, 3.0f, 8.0f, L"slot_shield.png");
    }

    void AddItem(ItemType type, float cx, float cy,
        const wchar_t* texPath = nullptr)
    {
        XMFLOAT4 color = { 1,1,1,1 };
        switch (type)
        {
        case ItemType::Fly:         color = { 0.3f, 0.8f, 1.0f, 1.0f }; break;
        case ItemType::PassThrough: color = { 0.4f, 1.0f, 0.5f, 1.0f }; break;
        case ItemType::Checkpoint:  color = { 1.0f, 0.9f, 0.2f, 1.0f }; break;
        case ItemType::Shield:      color = { 1.0f, 0.3f, 0.3f, 1.0f }; break;
        default: break;
        }

        auto* mat = new ColorMaterial(DefaultShaders, color, &Gfx);
        OwnedMaterials.push_back(mat);
        auto* srv = TexCache.Get(texPath);
        if (srv) mat->SetTexture(srv);

        auto* go = new GameObject(cx, cy);
        go->Scale = { 0.35f, 0.35f };
        go->AddComponent(new MeshRenderer(QuadMesh, mat));

        auto* ic = new ItemComp(type);
        ic->ItemState = &ItemStateData;
        go->AddComponent(ic);

        Items.push_back(go);
    }

    void AddRandomBox(float cx, float cy,
        const wchar_t* texPath = L"item_randombox.png")
    {
        auto* mat = new ColorMaterial(DefaultShaders, { 1.0f, 0.8f, 0.2f, 1.0f }, &Gfx);
        OwnedMaterials.push_back(mat);
        auto* srv = TexCache.Get(texPath);
        if (srv) mat->SetTexture(srv);

        auto* go = new GameObject(cx, cy);
        go->Scale = { 0.4f, 0.4f };
        go->AddComponent(new MeshRenderer(QuadMesh, mat));
        go->AddComponent(new RandomBoxComp());

        RandomBoxes.push_back(go);
    }

    void BuildRandomBoxes()
    {
        AddRandomBox(0.0f, 2.5f);
        AddRandomBox(3.0f, 6.0f);
        AddRandomBox(-2.0f, 10.0f);
    }

    void BuildPlayer()
    {
        auto* player = new GameObject(0.0f, 1.5f);
        player->Scale = { 0.6f, 0.6f };
        player->AddComponent(new MeshRenderer(QuadMesh, MatPlayer));

        auto* pc = new PlayerController();
        pc->Platforms = &Platforms;
        pc->ItemState = &ItemStateData;
        pc->Checkpoint = { 0.0f, 1.5f };
        player->AddComponent(pc);

        player->AddComponent(new JumpChargeBar(BarMesh, MatChargeBar));

        auto* slotUI = new ItemSlotUI();
        slotUI->ItemState = &ItemStateData;
        slotUI->pQuad = QuadMesh;
        slotUI->pCam = &Cam;
        slotUI->MatEmpty = MatSlotEmpty;
        slotUI->MatCpUsed = MatSlotCpUsed;
        for (int i = 0; i < PlayerItemState::SLOT_COUNT; ++i)
        {
            slotUI->MatIcon[i] = MatSlotIcon[i];
            slotUI->MatActive[i] = MatSlotActive[i];
        }
        player->AddComponent(slotUI);

        auto* rouletteUI = new RouletteUI();
        rouletteUI->pQuad = QuadMesh;
        for (int i = 0; i < RouletteState::ITEM_COUNT; ++i)
            rouletteUI->MatIcon[i] = MatSlotIcon[i];
        player->AddComponent(rouletteUI);

        World.push_back(player);
    }

    void Run()
    {
        MSG msg = {};
        while (msg.message != WM_QUIT && Running)
        {
            if (PeekMessage(&msg, 0, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&msg); DispatchMessage(&msg);
            }
            else { ProcessInput(); Update(); Render(); }
        }
    }

    void ProcessInput()
    {
        if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) Running = false;

        bool lbNow = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        if (lbNow && !MousePressed)
        {
            POINT pt; GetCursorPos(&pt); ScreenToClient(Win.hWnd, &pt);
            Vec2 w = Cam.ScreenToWorld((int)pt.x, (int)pt.y);
            printf("[Map] Click World: (%.3f, %.3f)\n", w.x, w.y);
        }
        MousePressed = lbNow;

        for (auto* go : World)       go->Input();
        for (auto* go : Platforms)   go->Input();
        for (auto* go : Items)       go->Input();
        for (auto* go : RandomBoxes) go->Input();
    }

    void Update()
    {
        float dt = Timer.Get();
        for (auto* go : Platforms)   go->Update(dt, &Gfx);
        for (auto* go : World)       go->Update(dt, &Gfx);
        for (auto* go : Items)       go->Update(dt, &Gfx);
        for (auto* go : RandomBoxes) go->Update(dt, &Gfx);
        if (!World.empty()) Cam.Follow(World[0]->Pos, dt);
    }

    void Render()
    {
        float bg[] = { 0.08f, 0.08f, 0.15f, 1.0f };
        Gfx.Context->ClearRenderTargetView(Gfx.RTV, bg);

        D3D11_VIEWPORT vp = { 0, 0, (float)Win.Width, (float)Win.Height, 0, 1 };
        Gfx.Context->RSSetViewports(1, &vp);
        Gfx.Context->OMSetRenderTargets(1, &Gfx.RTV, NULL);
        Gfx.Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        Cam.Upload(&Gfx);
        for (auto* go : Platforms)   go->Render(&Gfx);
        for (auto* go : Items)       go->Render(&Gfx);
        for (auto* go : World)       go->Render(&Gfx);
        for (auto* go : RandomBoxes) go->Render(&Gfx);

        Gfx.SwapChain->Present(1, 0);
    }
};

static GameLoop* g_Engine = nullptr;

LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m)
    {
    case WM_SIZE:
        if (g_Engine && g_Engine->Gfx.Context)
        {
            int nw = LOWORD(l), nh = HIWORD(l);
            if (nw > 0 && nh > 0)
            {
                g_Engine->Win.Width = nw;
                g_Engine->Win.Height = nh;
                g_Engine->Gfx.Context->OMSetRenderTargets(0, nullptr, nullptr);
                g_Engine->Gfx.RTV->Release(); g_Engine->Gfx.RTV = nullptr;
                g_Engine->Gfx.SwapChain->ResizeBuffers(0, nw, nh, DXGI_FORMAT_UNKNOWN, 0);
                g_Engine->Gfx.CreateRTV();
                g_Engine->Cam.ViewW = (float)nw;
                g_Engine->Cam.ViewH = (float)nh;
            }
        }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        break;
    }
    return DefWindowProc(h, m, w, l);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int)
{
    GameLoop engine;
    g_Engine = &engine;

    if (!engine.Initialize(hInst, WndProc))
    {
        MessageBoxA(NULL, "Initialization failed!", "Error", MB_OK);
        return -1;
    }

    engine.Run();
    g_Engine = nullptr;
    return 0;
}