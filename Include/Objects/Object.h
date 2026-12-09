#pragma once
#include <cstddef>
#include "Vertex/Vertex.h"
#include <vector>
#include <array>
#include <glm/glm.hpp>
#include <memory>

class Material;  // 面级材质（渲染材质）；只在需要成员调用时包含 Material/Material.h
class Texture2D; // 材质持有的贴图；这里只返回非拥有指针
class PthreadPool;

// World 可绘制对象的基类。物体拥有自己的模型变换，
// 并向外提供世界空间中的三角形供光栅化器使用。
class Object{
public:
    Object();
    virtual ~Object();

    virtual std::vector<std::array<Vertex, 3>> getVertices() const = 0;

    // 把世界空间三角形写入可复用缓冲，输出顺序与 getVertices() 一致。
    virtual void GetWorldTriangles(std::vector<std::array<Vertex, 3>>& triangles, PthreadPool* workers) const;

    // 返回从模型空间到世界空间的变换，顶点变换和 TAA 重投影共用这套定义。
    glm::mat4 GetModelMatrix() const;

    // 第 triangleIndex 个三角形（与 getVertices() 返回顺序一致）使用的材质；
    virtual const Material* GetTriangleMaterial(std::size_t /*triangleIndex*/) const
    {
        return nullptr;
    }

    // 便利封装：该三角形的漫反射贴图；无材质 / 材质无可用贴图时返回 nullptr。
    const Texture2D* GetTriangleDiffuseTexture(std::size_t triangleIndex) const;

    // 是否参与阴影贴图的投射（阴影“投射者”）。默认所有物体都投射；
    // 纯接收者（例如地面）可以返回 false，省掉它在光源深度通道里的光栅化。
    virtual bool CastsShadow() const { return true; }

    void SetPosition(const glm::vec4& newPosition);
    const glm::vec4& GetPosition() const;

    void SetRotation(const glm::vec3& newRotation);
    const glm::vec3& GetRotation() const;

    void SetScale(const glm::vec3& newScale);
    const glm::vec3& GetScale() const;

protected:
    glm::vec4 position;
    glm::vec3 rotation; //欧拉角，单位为度。
    glm::vec3 scale;
};
