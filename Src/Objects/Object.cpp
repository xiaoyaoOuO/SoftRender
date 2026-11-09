#include "Objects/Object.h"

Object::Object() : position(glm::vec4(0.0f, 0.0f, 0.0f, 1.0f)), rotation(glm::vec3(0.0f, 0.0f, 0.0f)), scale(glm::vec3(1.0f, 1.0f, 1.0f))
{

}

Object::~Object()
{
}

void Object::SetPosition(const glm::vec4& newPosition)
{
    position = newPosition;
}

const glm::vec4& Object::GetPosition() const
{
    return position;
}

void Object::SetRotation(const glm::vec3& newRotation)
{
    rotation = newRotation;
}

const glm::vec3& Object::GetRotation() const
{
    return rotation;
}

void Object::SetScale(const glm::vec3& newScale)
{
    scale = newScale;
}

const glm::vec3& Object::GetScale() const
{
    return scale;
}
