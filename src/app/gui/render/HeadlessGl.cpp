#include "app/gui/render/HeadlessGl.h"

#include "app/gui/GlLoader.h"
#include "app/gui/VulkanPrime.h"

#include <GLFW/glfw3.h>

namespace gui::render {

namespace {

std::string g_glfw_error;

void on_glfw_error(int, const char* text) { g_glfw_error = text ? text : ""; }

void* glfw_proc(const char* name) { return (void*)glfwGetProcAddress(name); }

}  // namespace

std::unique_ptr<HeadlessGl> HeadlessGl::create(std::string& err) {
    // Before any GL context (VulkanPrime.h).
    prime_vulkan_driver();
    glfwSetErrorCallback(on_glfw_error);
    if (!glfwInit()) {
        err = g_glfw_error;
        return nullptr;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* w = glfwCreateWindow(16, 16, "spirula render", nullptr, nullptr);
    if (!w) {
        err = g_glfw_error;
        glfwTerminate();
        return nullptr;
    }
    glfwMakeContextCurrent(w);
    glx::set_proc_loader(glfw_proc);
    if (!glx::init()) {
        err = "OpenGL 3.2 functions missing";
        glfwDestroyWindow(w);
        glfwTerminate();
        return nullptr;
    }
    std::unique_ptr<HeadlessGl> gl(new HeadlessGl());
    gl->_window = w;
    return gl;
}

HeadlessGl::~HeadlessGl() {
    if (_window) glfwDestroyWindow((GLFWwindow*)_window);
    glfwTerminate();
}

}  // namespace gui::render
