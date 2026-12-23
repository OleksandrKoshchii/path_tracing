#include "path_tracer.hpp"

void PathTracer::run()
{
    initWindow();
    vkContext = VulkanContext(window_, assetManager_);
    vkContext.update(scene);
    mainLoop(vkContext);
    cleanup(vkContext);
}

void PathTracer::initWindow()
{
	glfwInit();

	glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
	glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);

	window_ = glfwCreateWindow(WIDTH, HEIGHT, "Vulkan", nullptr, nullptr);

    glfwSetInputMode(window_, GLFW_CURSOR, GLFW_CURSOR_DISABLED);

    glfwGetCursorPos(window_, &inputInfo.lastMouseX, &inputInfo.lastMouseY);
}

void PathTracer::mainLoop(auto &vkContext)
{
    double lastTime = glfwGetTime();
    double accumulator = 0.0;   

    const double fixedDeltaTime = 1/60.f; 

    while (!glfwWindowShouldClose(window_)) 
    {
        glfwPollEvents();

        double currentTime = glfwGetTime();
        double deltaTime = currentTime - lastTime;
        lastTime = currentTime;

        if (deltaTime > 0.25) deltaTime = 0.25; 

        while (accumulator >= fixedDeltaTime)
        {
            fixedUpdate(static_cast<float>(fixedDeltaTime)); 
            
            accumulator -= fixedDeltaTime;
        }

        update(static_cast<float>(deltaTime));        

        vkContext.executePathTracing();
        //vkContext.drawFrame(VulkanContext::PipelineType::Compute);
        
    }
}

void PathTracer::fixedUpdate(float deltaTime)
{

}

void PathTracer::update(float deltaTime)
{
    processInput(deltaTime);
}

void PathTracer::processInput(float deltaTime)
{
    glfwGetCursorPos(window_, &inputInfo.mouseX, &inputInfo.mouseY);
    inputInfo.deltaMouseX = inputInfo.mouseX - inputInfo.lastMouseX;
    inputInfo.deltaMouseY = inputInfo.mouseY - inputInfo.lastMouseY;

    bool needUpdate = false;

    if(inputInfo.deltaMouseX != 0 || inputInfo.deltaMouseY != 0) needUpdate = true;

    glm::vec3 deltaPos{0.f, 0.f, 0.f};

    auto camInfo = scene.getCameraInfo();

    glm::vec3 forward = camInfo.dirForward;
    glm::vec3 right = glm::cross(camInfo.dirForward, camInfo.dirUp);
    float speed = camInfo.speed;

    if(glfwGetKey(window_, GLFW_KEY_W) == GLFW_PRESS)
    {
        deltaPos += forward * speed * deltaTime;
        needUpdate = true;
    }
    if(glfwGetKey(window_, GLFW_KEY_S) == GLFW_PRESS)
    {
        deltaPos -= forward * speed * deltaTime;
        needUpdate = true;
    }
    if(glfwGetKey(window_, GLFW_KEY_D) == GLFW_PRESS)
    {
        deltaPos += right * speed * deltaTime;
        needUpdate = true;
    }
    if(glfwGetKey(window_, GLFW_KEY_A) == GLFW_PRESS)
    {
        deltaPos -= right * speed * deltaTime;
        needUpdate = true;
    }

    if (glfwGetKey(window_, GLFW_KEY_0) == GLFW_PRESS) vkContext.debugBufferMode_ = 0; // Accumulation (reference)
if (glfwGetKey(window_, GLFW_KEY_1) == GLFW_PRESS) vkContext.debugBufferMode_ = 1; // Diffuse Radiance (1 SPP)
if (glfwGetKey(window_, GLFW_KEY_2) == GLFW_PRESS) vkContext.debugBufferMode_ = 2; // Specular Radiance (1 SPP)
if (glfwGetKey(window_, GLFW_KEY_3) == GLFW_PRESS) vkContext.debugBufferMode_ = 3; // Beauty Color (1 SPP noise)
if (glfwGetKey(window_, GLFW_KEY_4) == GLFW_PRESS) vkContext.debugBufferMode_ = 4; // Albedo
if (glfwGetKey(window_, GLFW_KEY_5) == GLFW_PRESS) vkContext.debugBufferMode_ = 5; // World Normals
if (glfwGetKey(window_, GLFW_KEY_6) == GLFW_PRESS) vkContext.debugBufferMode_ = 6; // Linear ViewZ
if (glfwGetKey(window_, GLFW_KEY_7) == GLFW_PRESS) vkContext.debugBufferMode_ = 7; // Motion Vectors
if (glfwGetKey(window_, GLFW_KEY_8) == GLFW_PRESS) vkContext.debugBufferMode_ = 8; // Roughness
if (glfwGetKey(window_, GLFW_KEY_9) == GLFW_PRESS) vkContext.debugBufferMode_ = 9; // Smooth

if (glfwGetKey(window_, GLFW_KEY_F1) == GLFW_PRESS) {
    vkContext.useDenoiser_ = false;
    vkContext.debugBufferMode_ = 0;
}
if (glfwGetKey(window_, GLFW_KEY_F2) == GLFW_PRESS) {
    vkContext.switchDenoiserAlgorithm(NrdAlgorithm::Reblur);
}
if (glfwGetKey(window_, GLFW_KEY_F3) == GLFW_PRESS) {
    vkContext.switchDenoiserAlgorithm(NrdAlgorithm::Relax);
}




    scene.updateCamInfo(inputInfo.deltaMouseX, inputInfo.deltaMouseY, deltaPos);

    //if(needUpdate) vkContext.update(scene);
    vkContext.update(scene);

    inputInfo.lastMouseX = inputInfo.mouseX;
    inputInfo.lastMouseY = inputInfo.mouseY;
}

void PathTracer::cleanup(auto &vkContext)
{
    vkContext.cleanup(); 

    glfwDestroyWindow(window_);

    glfwTerminate();
}