
#pragma once
#include "World.h"
#include <array>

World::World(/* args */)
{
}

World::~World()
{
}


void World::Tick(float deltaTime)
{
    std::vector<std::array<Vertex, 3>> vertices;
    //Model transformation for each object
    for (auto& object : objects)
    {
        auto objectVertices = object->getVertices();
        vertices.insert(vertices.end(), objectVertices.begin(), objectVertices.end());
    }
    //View transformation
    glm::mat4 viewMatrix = camera.getViewMatrix();
    glm::mat4 projectionMatrix = camera.getProjectionMatrix();
    glm::mat4 vpMatrix = projectionMatrix * viewMatrix;
    for (std::array<Vertex, 3>& vertex : vertices)
    {
        vertex[0] = vertex[0] * vpMatrix;
        vertex[1] = vertex[1] * vpMatrix;
        vertex[2] = vertex[2] * vpMatrix;

        //透视除法
        vertex[0] *= (1.0f / vertex[0].getPosition().w);
        vertex[1] *= (1.0f / vertex[1].getPosition().w);
        vertex[2] *= (1.0f / vertex[2].getPosition().w);
    }

    //Rasterization and rendering would be implemented here
    
}
