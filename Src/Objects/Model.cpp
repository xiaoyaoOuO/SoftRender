#include "Objects/Model.h"
#include <utility>

Model::Model() = default;

Model::Model(const std::string& objPath)
{
    Load(objPath);
}

bool Model::Load(const std::filesystem::path& objPath, std::string* error)
{
    ObjMesh newMesh;
    if (!ObjLoader::Load(objPath, newMesh, error))
    {
        loaded = false;
        return false;
    }

    mesh = std::move(newMesh);
    loaded = true;
    return true;
}
