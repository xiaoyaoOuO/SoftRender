#pragma once
#include <Object.h>
#include <Camera/Camera.h>
#include <Rasterizer/Rasterizer.h>
#include <memory>

class World
{
public:
    World();
    ~World();

    void Tick(float deltaTime);
private:
    std::vector<std::shared_ptr<Object>> objects;

    Camera camera;

    Rasterizer rasterizer;
};
