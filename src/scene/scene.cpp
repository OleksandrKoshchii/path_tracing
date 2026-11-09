#include "scene.hpp"

const CameraInfo& Scene::getCameraInfo() const
{
    return camInfo_;
}

void Scene::updateCamInfo(double dX, double dY, glm::vec3 &deltaPos)
{
    camInfo_.position += deltaPos;

    camInfo_.yaw   += static_cast<float>(dX) * camInfo_.sensitivity;
    camInfo_.pitch -= static_cast<float>(dY) * camInfo_.sensitivity;

    if (camInfo_.pitch > 89.0f)  camInfo_.pitch = 89.0f;
    if (camInfo_.pitch < -89.0f) camInfo_.pitch = -89.0f;

    if (camInfo_.yaw >= 360.0f) camInfo_.yaw -= 360.0f;
    if (camInfo_.yaw < 0.0f)    camInfo_.yaw += 360.0f;

    float radYaw   = glm::radians(camInfo_.yaw);
    float radPitch = glm::radians(camInfo_.pitch);

    glm::vec3 newForward;
    newForward.x =  sin(radYaw) * cos(radPitch);
    newForward.y =  sin(radPitch);
    newForward.z = -cos(radYaw) * cos(radPitch);
    
    camInfo_.dirForward = glm::normalize(newForward);
}

/*
            ^ +Y
            |
            |
            |
            |
            |
            ------------> -Z
           /
          /
         /
        /+X

(yaw = 0, pitch = 0) => forward = (0, 0, -1)
(yaw = pi/2, pitch = 0) => forward = (1, 0, 0)
(pitch = += pi/2) => forward = +=(0, 1, 0)
*/