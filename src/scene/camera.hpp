#pragma once

#include <glm/glm.hpp>
#include <cstdint>

struct PushData
{
    glm::mat4 invProjView;
    glm::mat4 projView;
    glm::mat4 prevProjView; 
    glm::vec3 position;
    float width;
    float height;
    uint32_t sampleIndex;
};

struct CameraInfo
{
    glm::vec3 position;
    glm::vec3 dirForward;
    glm::vec3 dirUp;
    float fovy; //radians
    float yaw;
    float pitch;
    float sensitivity;
    float speed;
};