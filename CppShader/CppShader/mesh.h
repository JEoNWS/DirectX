#pragma once

#include "common.h"

// 메시 하나를 그리는 데 필요한 GPU 객체 묶음
class Mesh 
{
public:
    ComPtr<ID3D11Buffer> vb, ib;
    UINT indexCount = 0;
};                              

// CPU 배열만 만든다. 아직 GPU 객체가 아니다.
void GenerateSphere(std::vector<Vertex>& verts, std::vector<uint16_t>& idx, int stacks, int slices);

void GenerateCube(std::vector<Vertex>& verts, std::vector<uint16_t>& idx);

HRESULT CreateMesh(ComPtr<ID3D11Device> device, std::vector<Vertex>& verts, std::vector<uint16_t>& idx, Mesh& mesh);