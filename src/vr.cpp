// SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vr.hpp"

#include <stdexcept>

#ifdef FRACTALUST_OPENXR

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string_view>
#include <vector>

#include "gl_api.hpp"
#include "renderer.hpp"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX 1
#endif
#include <windows.h>
#include <unknwn.h>
#undef near
#undef far
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_OPENGL
#else
#include <dlfcn.h>
struct _XDisplay;
typedef struct _XDisplay Display;
typedef struct __GLXFBConfigRec* GLXFBConfig;
typedef unsigned long GLXDrawable;
typedef struct __GLXcontextRec* GLXContext;
typedef void* EGLDisplay;
typedef void* EGLConfig;
typedef void* EGLContext;
typedef unsigned int EGLenum;
#define XR_USE_PLATFORM_XLIB
#define XR_USE_PLATFORM_EGL
#define XR_USE_GRAPHICS_API_OPENGL
#endif
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#if defined(FRACTALUST_OPENVR) && !defined(_WIN32)
#include <fcntl.h>
#include <openvr/openvr.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace {

/** SteamVR takes errors that are already there for its own */
void forget_gl_errors()
{
  for (int i = 0; i < 64 && glGetError() != GL_NO_ERROR; ++i) {}
}

constexpr int SAMPLES = 4;
constexpr auto STEREO = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;

constexpr char MIRROR_VERTEX[] = R"(#version 330 core
uniform vec4 uv_rect;
out vec2 uv;
void main()
{
  vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1);
  uv = mix(uv_rect.xy, uv_rect.zw, p);
  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr char MIRROR_FRAGMENT[] = R"(#version 330 core
uniform sampler2D eye_texture;
in vec2 uv;
out vec4 color;
void main()
{
  color = texture(eye_texture, uv);
}
)";

// SteamVR's proximity button, from a side process. A second VR_Init in this
// process is the OpenXR session's own client: SteamVR rejects it and the
// headset stops being the scene. A headset without that sensor falls back
// to standby. The button counts only after it has once read as covered, so
// a stuck clear reading cannot hide the headset.
struct Wear
{
  bool listening = false;
  bool has_sensor = false;
  bool seen_covered = false;
  bool near = false;
  bool standby_known = false;
  bool in_standby = false;
  bool announced = false;
#if defined(FRACTALUST_OPENVR) && !defined(_WIN32)
  int fd = -1;
  pid_t pid = 0;
#endif

  void start(char const* runtime)
  {
#if defined(FRACTALUST_OPENVR) && !defined(_WIN32)
    if (!runtime || !std::strstr(runtime, "SteamVR")) {
      return;
    }
    int sp[2] = {-1, -1};
    if (pipe(sp) != 0) {
      return;
    }
    char exe[4096];
    ssize_t const n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    if (n < 0) {
      close(sp[0]);
      close(sp[1]);
      return;
    }
    exe[n] = 0;
    char flag[] = "--openvr-wear";
    char* args[] = {exe, flag, nullptr};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, sp[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&actions, sp[0]);
    posix_spawn_file_actions_addclose(&actions, sp[1]);
    int const rc = posix_spawn(&pid, exe, &actions, nullptr, args, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(sp[1]);
    if (rc != 0) {
      close(sp[0]);
      pid = 0;
      fprintf(stderr, "fractalust: the proximity sensor is not readable\n");
      return;
    }
    fd = sp[0];
    fcntl(fd, F_SETFL, O_NONBLOCK);
    listening = true;
#else
    (void)runtime;
#endif
  }

  void stop()
  {
#if defined(FRACTALUST_OPENVR) && !defined(_WIN32)
    if (pid > 0) {
      kill(pid, SIGTERM);
      waitpid(pid, nullptr, 0);
      pid = 0;
    }
    if (fd >= 0) {
      close(fd);
    }
    fd = -1;
    listening = false;
#endif
  }

  void poll()
  {
#if defined(FRACTALUST_OPENVR) && !defined(_WIN32)
    if (fd < 0) {
      return;
    }
    unsigned char byte = 0;
    bool got = false;
    while (true) {
      ssize_t const n = read(fd, &byte, 1);
      if (n == 1) {
        got = true;
        continue;
      }
      if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
        close(fd);
        fd = -1;
        if (pid > 0) {
          waitpid(pid, nullptr, 0);
          pid = 0;
        }
        listening = false;
        has_sensor = false;
        standby_known = false;
        return;
      }
      break;
    }
    if (!got || (byte & 0x01) == 0) {
      return;
    }
    // bit 0 sample, bit 1 sensor, bit 2 covered, bit 3 standby known, bit 4 in standby
    if (byte & 0x02) {
      has_sensor = true;
      near = (byte & 0x04) != 0;
      if (near) {
        seen_covered = true;
      }
      standby_known = false;
    } else {
      has_sensor = false;
      standby_known = (byte & 0x08) != 0;
      in_standby = (byte & 0x10) != 0;
    }
    if (announced) {
      return;
    }
    if (has_sensor && seen_covered) {
      fprintf(stderr, "fractalust: auto follows the proximity sensor\n");
      announced = true;
    } else if (!has_sensor && standby_known) {
      fprintf(stderr, "fractalust: no proximity sensor; auto follows standby\n");
      announced = true;
    }
#endif
  }
};

#if defined(_WIN32)
// SDL loads opengl32.dll dynamically; read the current WGL context from it.
template<typename F>
F wgl_function(char const* name)
{
  if (HMODULE const mod = GetModuleHandleA("opengl32.dll")) {
    return reinterpret_cast<F>(reinterpret_cast<void*>(GetProcAddress(mod, name)));
  }
  return nullptr;
}

std::optional<XrGraphicsBindingOpenGLWin32KHR> wgl_binding()
{
  auto const get_context = wgl_function<HGLRC(WINAPI*)()>("wglGetCurrentContext");
  auto const get_dc = wgl_function<HDC(WINAPI*)()>("wglGetCurrentDC");
  if (!get_context || !get_dc) {
    return std::nullopt;
  }
  HGLRC const ctx = get_context();
  HDC const dc = get_dc();
  if (!ctx || !dc) {
    return std::nullopt;
  }
  XrGraphicsBindingOpenGLWin32KHR binding{};
  binding.type = XR_TYPE_GRAPHICS_BINDING_OPENGL_WIN32_KHR;
  binding.hDC = dc;
  binding.hGLRC = ctx;
  return binding;
}
#else
/** SteamVR needs these libraries but does not know where NixOS has them. It
    finds them by name if they are already loaded, the package has them in the
    RUNPATH of this program. Without libuuid there is no runtime, without the
    Vulkan loader xrCreateInstance() fails. Other systems do not need this. */
void preload_libraries()
{
  for (char const* name : {"libuuid.so.1", "libGL.so.1", "libEGL.so.1", "libvulkan.so.1"}) {
    dlopen(name, RTLD_NOW | RTLD_GLOBAL);
  }
}

template<typename F>
F library_function(char const* name)
{
  void* p = dlsym(RTLD_DEFAULT, name);
  for (char const* library : {"libGLX.so.0", "libGL.so.1", "libEGL.so.1", "libX11.so.6"}) {
    if (p) {
      break;
    }
    if (void* const h = dlopen(library, RTLD_LAZY | RTLD_NOLOAD)) {
      p = dlsym(h, name);
    }
  }
  return reinterpret_cast<F>(p);
}

std::optional<XrGraphicsBindingOpenGLXlibKHR> glx_binding()
{
  auto const get_context = library_function<GLXContext (*)()>("glXGetCurrentContext");
  auto const get_display = library_function<Display* (*)()>("glXGetCurrentDisplay");
  auto const get_drawable = library_function<GLXDrawable (*)()>("glXGetCurrentDrawable");
  if (!get_context || !get_display || !get_drawable) {
    return std::nullopt;
  }
  GLXContext const ctx = get_context();
  if (!ctx) {
    return std::nullopt;
  }
  XrGraphicsBindingOpenGLXlibKHR binding{};
  binding.type = XR_TYPE_GRAPHICS_BINDING_OPENGL_XLIB_KHR;
  binding.glxContext = ctx;
  binding.xDisplay = get_display();
  binding.glxDrawable = get_drawable();
  auto const query = library_function<int (*)(Display*, GLXContext, int, int*)>("glXQueryContext");
  auto const choose =
    library_function<GLXFBConfig* (*)(Display*, int, int const*, int*)>("glXChooseFBConfig");
  auto const attrib =
    library_function<int (*)(Display*, GLXFBConfig, int, int*)>("glXGetFBConfigAttrib");
  auto const xfree = library_function<int (*)(void*)>("XFree");
  constexpr int GLX_FBCONFIG_ID = 0x8013;
  constexpr int GLX_SCREEN = 0x800C;
  constexpr int GLX_VISUAL_ID = 0x800B;
  int id = 0;
  int screen = 0;
  if (query && choose && query(binding.xDisplay, binding.glxContext, GLX_FBCONFIG_ID, &id) == 0 &&
      query(binding.xDisplay, binding.glxContext, GLX_SCREEN, &screen) == 0) {
    int const attributes[] = {GLX_FBCONFIG_ID, id, 0};
    int count = 0;
    if (GLXFBConfig* const configs = choose(binding.xDisplay, screen, attributes, &count)) {
      if (count > 0) {
        int visual = 0;
        binding.glxFBConfig = configs[0];
        if (attrib && attrib(binding.xDisplay, configs[0], GLX_VISUAL_ID, &visual) == 0) {
          binding.visualid = static_cast<uint32_t>(visual);
        }
      }
      if (xfree) {
        xfree(configs);
      }
    }
  }
  return binding;
}

std::optional<XrGraphicsBindingEGLMNDX> egl_binding()
{
  auto const get_context = library_function<EGLContext (*)()>("eglGetCurrentContext");
  auto const get_display = library_function<EGLDisplay (*)()>("eglGetCurrentDisplay");
  auto const get_proc = library_function<PFN_xrEglGetProcAddressMNDX>("eglGetProcAddress");
  if (!get_context || !get_display || !get_proc) {
    return std::nullopt;
  }
  EGLContext const ctx = get_context();
  if (!ctx) {
    return std::nullopt;
  }
  XrGraphicsBindingEGLMNDX binding{};
  binding.type = XR_TYPE_GRAPHICS_BINDING_EGL_MNDX;
  binding.context = ctx;
  binding.display = get_display();
  binding.getProcAddress = get_proc;
  auto const query =
    library_function<unsigned (*)(EGLDisplay, EGLContext, int, int*)>("eglQueryContext");
  auto const choose = library_function<unsigned (*)(EGLDisplay, int const*, EGLConfig*, int, int*)>(
    "eglChooseConfig");
  constexpr int EGL_CONFIG_ID = 0x3028;
  constexpr int EGL_NONE = 0x3038;
  int id = 0;
  int count = 0;
  if (query && choose && query(binding.display, binding.context, EGL_CONFIG_ID, &id)) {
    int const attributes[] = {EGL_CONFIG_ID, id, EGL_NONE};
    choose(binding.display, attributes, &binding.config, 1, &count);
  }
  return binding;
}
#endif

vr::Matrix to_matrix(XrPosef const& pose)
{
  auto const& q = pose.orientation;
  auto const& p = pose.position;
  return vr::pose(q.x, q.y, q.z, q.w, {p.x, p.y, p.z});
}

} // namespace

struct VrSession::Impl
{
  /** Drawn with multisampling, resolved to a texture and copied to the swapchain,
      as the formats have to be the same for resolving */
  struct Target
  {
    XrSwapchain swapchain = XR_NULL_HANDLE;
    std::vector<XrSwapchainImageOpenGLKHR> images;
    int width = 0;
    int height = 0;
    GLuint draw_buffer = 0;
    GLuint resolved_buffer = 0;
    GLuint swapchain_buffer = 0;
    GLuint resolved = 0;                   // texture
    std::array<GLuint, 2> renderbuffers{}; // color, depth
  };

  XrInstance instance = XR_NULL_HANDLE;
  XrSystemId system = XR_NULL_SYSTEM_ID;
  XrSession session = XR_NULL_HANDLE;
  XrSpace space = XR_NULL_HANDLE;
  XrEnvironmentBlendMode blend_mode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
  std::string description;
  bool running = false;
  bool ended = false; // the runtime has quit or wants the headset back
  bool frame_begun = false;
  bool presence_ext = false;
  bool user_present = true;
  bool recenter = false;
  Wear wear;
  XrSessionState session_state = XR_SESSION_STATE_UNKNOWN;
  XrTime display_time = 0;
  std::array<XrView, 2> views{};
  std::array<Target, 2> targets{};
  GLuint mirror_program = 0;
  GLuint mirror_vao = 0;
  vr::Matrix seat = vr::pose(0, 0, 0, 1, {0, 0, 0}); // in the space of the runtime

  Impl() = default;
  Impl(Impl const&) = delete;
  Impl& operator=(Impl const&) = delete;
  ~Impl();

  void check(XrResult result, std::string const& what) const;
  bool create_instance(bool egl);
  void create_target(Target& target, XrViewConfigurationView const& config, int64_t format);
  void init();
  void poll();
  void end(bool show);
  bool worn() const
  {
    // A clear button is "off" only after the sensor has been covered once.
    if (wear.has_sensor && wear.seen_covered) {
      return wear.near;
    }
    if (!wear.has_sensor && wear.standby_known) {
      return !wear.in_standby;
    }
    if (presence_ext) {
      return user_present;
    }
    return session_state == XR_SESSION_STATE_VISIBLE ||
           session_state == XR_SESSION_STATE_FOCUSED;
  }
};

VrSession::Impl::~Impl()
{
  glDeleteVertexArrays(1, &mirror_vao);
  glDeleteProgram(mirror_program);
  for (Target& target : targets) {
    glDeleteFramebuffers(1, &target.draw_buffer);
    glDeleteFramebuffers(1, &target.resolved_buffer);
    glDeleteFramebuffers(1, &target.swapchain_buffer);
    glDeleteTextures(1, &target.resolved);
    glDeleteRenderbuffers(2, target.renderbuffers.data());
  }
  // This also destroys what belongs to them
  if (session != XR_NULL_HANDLE) {
    xrDestroySession(session);
  }
  if (instance != XR_NULL_HANDLE) {
    xrDestroyInstance(instance);
  }
  wear.stop();
}

void VrSession::Impl::check(XrResult result, std::string const& what) const
{
  if (XR_SUCCEEDED(result)) {
    return;
  }
  char name[XR_MAX_RESULT_STRING_SIZE] = {};
  if (instance == XR_NULL_HANDLE || XR_FAILED(xrResultToString(instance, result, name))) {
    snprintf(name, sizeof(name), "error %d", static_cast<int>(result));
  }
  throw std::runtime_error("OpenXR: " + what + ": " + name);
}

bool VrSession::Impl::create_instance(bool egl)
{
  uint32_t count = 0;
  if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr))) {
    throw std::runtime_error("OpenXR: no runtime found, start SteamVR, Monado or WiVRn, or set "
                             "$XR_RUNTIME_JSON");
  }
  std::vector<XrExtensionProperties> available(count, {XR_TYPE_EXTENSION_PROPERTIES, nullptr, {}, 0});
  check(xrEnumerateInstanceExtensionProperties(nullptr, count, &count, available.data()),
        "cannot list extensions");

  std::vector<char const*> extensions = {XR_KHR_OPENGL_ENABLE_EXTENSION_NAME};
#if !defined(_WIN32)
  if (egl) {
    extensions.push_back(XR_MNDX_EGL_ENABLE_EXTENSION_NAME);
  }
#else
  (void)egl;
#endif
  for (std::string_view const name : extensions) {
    if (std::none_of(available.begin(), available.end(),
                     [&](auto const& e) { return name == e.extensionName; })) {
      throw std::runtime_error("OpenXR: the runtime does not support " + std::string(name) +
                               (egl ? ", which a Wayland window needs; update it" : ""));
    }
  }
  bool const presence_available = std::any_of(available.begin(), available.end(), [](auto const& e) {
    return std::string_view(e.extensionName) == XR_EXT_USER_PRESENCE_EXTENSION_NAME;
  });
  if (presence_available) {
    extensions.push_back(XR_EXT_USER_PRESENCE_EXTENSION_NAME);
  }

  XrInstanceCreateInfo info{};
  info.type = XR_TYPE_INSTANCE_CREATE_INFO;
  // SteamVR makes a key from this, so no special characters
  snprintf(info.applicationInfo.applicationName, XR_MAX_APPLICATION_NAME_SIZE, "Fractalust");
  info.applicationInfo.applicationVersion = 1;
  info.applicationInfo.apiVersion = XR_API_VERSION_1_0;
  info.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
  info.enabledExtensionNames = extensions.data();
  XrResult const result = xrCreateInstance(&info, &instance);
  if (XR_FAILED(result)) {
    instance = XR_NULL_HANDLE;
  }
  check(result, "cannot connect to the runtime, is it running? Start SteamVR from Steam first, its "
                "log is logs/xrclient_fractalust.txt there");
  return presence_available;
}

void VrSession::Impl::create_target(Target& target, XrViewConfigurationView const& config,
                                    int64_t format)
{
  XrSwapchainCreateInfo info{};
  info.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
  info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
  info.format = format;
  info.sampleCount = 1;
  info.width = config.recommendedImageRectWidth;
  info.height = config.recommendedImageRectHeight;
  info.faceCount = 1;
  info.arraySize = 1;
  info.mipCount = 1;
  forget_gl_errors();
  check(xrCreateSwapchain(session, &info, &target.swapchain), "cannot create a swapchain");
  uint32_t count = 0;
  check(xrEnumerateSwapchainImages(target.swapchain, 0, &count, nullptr), "no swapchain images");
  target.images.assign(count, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_KHR, nullptr, 0});
  check(xrEnumerateSwapchainImages(
          target.swapchain, count, &count,
          reinterpret_cast<XrSwapchainImageBaseHeader*>(target.images.data())),
        "no swapchain images");
  target.width = static_cast<int>(info.width);
  target.height = static_cast<int>(info.height);

  glGenTextures(1, &target.resolved);
  glBindTexture(GL_TEXTURE_2D, target.resolved);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, target.width, target.height, 0, GL_RGBA,
               GL_UNSIGNED_BYTE, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glGenFramebuffers(1, &target.resolved_buffer);
  glBindFramebuffer(GL_FRAMEBUFFER, target.resolved_buffer);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.resolved, 0);
  glGenFramebuffers(1, &target.swapchain_buffer);

  int max_samples = 0;
  glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
  int const samples = std::min(SAMPLES, max_samples);
  glGenRenderbuffers(2, target.renderbuffers.data());
  glGenFramebuffers(1, &target.draw_buffer);
  glBindFramebuffer(GL_FRAMEBUFFER, target.draw_buffer);
  auto const attach = [&](GLuint buffer, GLenum internal_format, GLenum attachment) {
    glBindRenderbuffer(GL_RENDERBUFFER, buffer);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, internal_format, target.width,
                                     target.height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, buffer);
  };
  attach(target.renderbuffers[0], GL_RGBA8, GL_COLOR_ATTACHMENT0);
  attach(target.renderbuffers[1], GL_DEPTH_COMPONENT24, GL_DEPTH_ATTACHMENT);
  bool const ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  if (!ok) {
    throw std::runtime_error("cannot create the framebuffer of an eye");
  }
}

void VrSession::Impl::init()
{
  bool presence_available = false;
#if defined(_WIN32)
  auto const wgl = wgl_binding();
  if (!wgl) {
    throw std::runtime_error("OpenXR: the window has no current OpenGL/WGL context");
  }
  presence_available = create_instance(false);
#else
  preload_libraries();
  auto const glx = glx_binding();
  auto const egl = glx ? std::nullopt : egl_binding();
  if (!glx && !egl) {
    throw std::runtime_error("OpenXR: the window uses neither GLX nor EGL");
  }
  presence_available = create_instance(egl.has_value());
#endif
  XrInstanceProperties runtime{};
  runtime.type = XR_TYPE_INSTANCE_PROPERTIES;
  check(xrGetInstanceProperties(instance, &runtime), "no runtime properties");

  XrSystemGetInfo system_info{};
  system_info.type = XR_TYPE_SYSTEM_GET_INFO;
  system_info.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
  check(xrGetSystem(instance, &system_info, &system),
        std::string("no headset found by ") + runtime.runtimeName);
  XrSystemUserPresencePropertiesEXT presence{};
  presence.type = XR_TYPE_SYSTEM_USER_PRESENCE_PROPERTIES_EXT;
  XrSystemProperties headset{};
  headset.type = XR_TYPE_SYSTEM_PROPERTIES;
  if (presence_available) {
    headset.next = &presence;
  }
  check(xrGetSystemProperties(instance, system, &headset), "no headset properties");
  // Kept for a runtime that has neither SteamVR's sensor nor its standby.
  presence_ext = presence_available && presence.supportsUserPresence != XR_FALSE;

  // It is an error to create a session without asking for this
  PFN_xrGetOpenGLGraphicsRequirementsKHR get_requirements = nullptr;
  check(xrGetInstanceProcAddr(instance, "xrGetOpenGLGraphicsRequirementsKHR",
                              reinterpret_cast<PFN_xrVoidFunction*>(&get_requirements)),
        "no OpenGL support");
  XrGraphicsRequirementsOpenGLKHR requirements{};
  requirements.type = XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_KHR;
  check(get_requirements(instance, system, &requirements), "no OpenGL support");

  uint32_t count = 0;
  std::array<XrViewConfigurationView, 2> configs{};
  configs.fill({XR_TYPE_VIEW_CONFIGURATION_VIEW, nullptr, 0, 0, 0, 0, 0, 0});
  check(xrEnumerateViewConfigurationViews(instance, system, STEREO, 2, &count, configs.data()),
        "the headset is not stereoscopic");
  // The first one is what the runtime prefers
  check(xrEnumerateEnvironmentBlendModes(instance, system, STEREO, 0, &count, nullptr),
        "no blend modes");
  std::vector<XrEnvironmentBlendMode> modes(count);
  check(xrEnumerateEnvironmentBlendModes(instance, system, STEREO, count, &count, modes.data()),
        "no blend modes");
  if (!modes.empty()) {
    blend_mode = modes.front();
  }

  XrSessionCreateInfo session_info{};
  session_info.type = XR_TYPE_SESSION_CREATE_INFO;
#if defined(_WIN32)
  session_info.next = static_cast<void const*>(&*wgl);
#else
  session_info.next = glx ? static_cast<void const*>(&*glx) : static_cast<void const*>(&*egl);
#endif
  session_info.systemId = system;
  forget_gl_errors();
  check(xrCreateSession(instance, &session_info, &session), "cannot create a session");

  XrReferenceSpaceCreateInfo space_info{};
  space_info.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
  space_info.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
  space_info.poseInReferenceSpace.orientation.w = 1;
  check(xrCreateReferenceSpace(session, &space_info, &space), "cannot create a space");

  check(xrEnumerateSwapchainFormats(session, 0, &count, nullptr), "no swapchain formats");
  std::vector<int64_t> formats(count);
  check(xrEnumerateSwapchainFormats(session, count, &count, formats.data()),
        "no swapchain formats");
  // Our colors are sRGB and are copied without conversion
  if (std::find(formats.begin(), formats.end(), GL_SRGB8_ALPHA8) == formats.end()) {
    throw std::runtime_error("OpenXR: the runtime has no sRGB format");
  }
  for (size_t i = 0; i < 2; ++i) {
    create_target(targets[i], configs[i], GL_SRGB8_ALPHA8);
  }
  mirror_program = link_program(MIRROR_VERTEX, MIRROR_FRAGMENT);
  glGenVertexArrays(1, &mirror_vao);
  description = std::string(runtime.runtimeName) + ", " + headset.systemName + ", " +
                std::to_string(targets[0].width) + "x" + std::to_string(targets[0].height) +
                " per eye, " +
#if defined(_WIN32)
                "WGL";
#else
                (glx ? "GLX" : "EGL");
#endif
  wear.start(runtime.runtimeName);
  if (!wear.listening && !presence_ext) {
    fprintf(stderr, "fractalust: headset has no presence sensor; auto follows whether it is "
                    "showing the picture\n");
  }
}

void VrSession::Impl::poll()
{
  wear.poll();
  XrEventDataBuffer event{};
  event.type = XR_TYPE_EVENT_DATA_BUFFER;
  XrResult result;
  while ((result = xrPollEvent(instance, &event)) == XR_SUCCESS) {
    if (event.type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING &&
        reinterpret_cast<XrEventDataReferenceSpaceChangePending const&>(event).referenceSpaceType ==
          XR_REFERENCE_SPACE_TYPE_LOCAL) {
      seat = vr::pose(0, 0, 0, 1, {0, 0, 0}); // recentered with the runtime's own means
      recenter = false;
    } else if (event.type == XR_TYPE_EVENT_DATA_USER_PRESENCE_CHANGED_EXT) {
      auto const& presence = reinterpret_cast<XrEventDataUserPresenceChangedEXT const&>(event);
      if (presence.session == session) {
        user_present = presence.isUserPresent != XR_FALSE;
      }
    } else if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
      auto const state = reinterpret_cast<XrEventDataSessionStateChanged const&>(event).state;
      session_state = state;
      switch (state) {
      case XR_SESSION_STATE_READY: {
        XrSessionBeginInfo info{};
        info.type = XR_TYPE_SESSION_BEGIN_INFO;
        info.primaryViewConfigurationType = STEREO;
        running = XR_SUCCEEDED(xrBeginSession(session, &info));
        break;
      }
      case XR_SESSION_STATE_STOPPING:
        running = false;
        xrEndSession(session);
        break;
      case XR_SESSION_STATE_EXITING:
      case XR_SESSION_STATE_LOSS_PENDING:
        running = false; // the game goes on in the window
        ended = true;
        break;
      default:
        break;
      }
    } else if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
      running = false;
      ended = true;
    }
    event = {};
    event.type = XR_TYPE_EVENT_DATA_BUFFER;
  }
  if (XR_FAILED(result)) { // It has crashed.
    running = false;
    ended = true;
  }
}

void VrSession::Impl::end(bool show)
{
  if (!frame_begun) {
    return;
  }
  frame_begun = false;
  std::array<XrCompositionLayerProjectionView, 2> layer_views{};
  for (size_t i = 0; i < 2; ++i) {
    layer_views[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
    layer_views[i].pose = views[i].pose;
    layer_views[i].fov = views[i].fov;
    layer_views[i].subImage.swapchain = targets[i].swapchain;
    layer_views[i].subImage.imageRect.extent = {targets[i].width, targets[i].height};
  }
  XrCompositionLayerProjection layer{};
  layer.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
  layer.space = space;
  layer.viewCount = 2;
  layer.views = layer_views.data();
  auto const* const layers = reinterpret_cast<XrCompositionLayerBaseHeader const*>(&layer);
  XrFrameEndInfo info{};
  info.type = XR_TYPE_FRAME_END_INFO;
  info.displayTime = display_time;
  info.environmentBlendMode = blend_mode;
  info.layerCount = show ? 1 : 0;
  info.layers = show ? &layers : nullptr;
  forget_gl_errors();
  xrEndFrame(session, &info);
}

VrSession::VrSession() : m_impl(std::make_unique<Impl>())
{
  m_impl->init();
}

VrSession::~VrSession() = default;

std::string const& VrSession::description() const
{
  return m_impl->description;
}

VrSession::Step VrSession::begin_frame(vr::Eyes& eyes, bool window_when_off)
{
  Impl& s = *m_impl;
  s.poll();
  if (!s.running) {
    return Step::IDLE;
  }
  XrFrameWaitInfo wait_info{};
  wait_info.type = XR_TYPE_FRAME_WAIT_INFO;
  XrFrameState state{};
  state.type = XR_TYPE_FRAME_STATE;
  if (XR_FAILED(xrWaitFrame(s.session, &wait_info, &state))) {
    return Step::IDLE;
  }
  XrFrameBeginInfo begin_info{};
  begin_info.type = XR_TYPE_FRAME_BEGIN_INFO;
  forget_gl_errors();
  if (XR_FAILED(xrBeginFrame(s.session, &begin_info))) {
    return Step::IDLE;
  }
  s.frame_begun = true;
  s.display_time = state.predictedDisplayTime;
  // Still waited, so the runtime keeps the session. The window draws instead.
  if (window_when_off && !s.worn()) {
    s.end(false);
    return Step::WINDOW;
  }

  XrViewLocateInfo locate_info{};
  locate_info.type = XR_TYPE_VIEW_LOCATE_INFO;
  locate_info.viewConfigurationType = STEREO;
  locate_info.displayTime = s.display_time;
  locate_info.space = s.space;
  XrViewState view_state{};
  view_state.type = XR_TYPE_VIEW_STATE;
  uint32_t count = 0;
  s.views.fill({XR_TYPE_VIEW, nullptr, {}, {}});
  if (!state.shouldRender ||
      XR_FAILED(xrLocateViews(s.session, &locate_info, &view_state, 2, &count, s.views.data())) ||
      count != 2 || !(view_state.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT)) {
    s.end(false);
    return Step::SKIP;
  }
  if (!(view_state.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT)) {
    for (XrView& view : s.views) {
      view.pose.position = {};
    }
  }

  if (s.recenter) {
    s.recenter = false;
    s.seat = vr::level_seat(to_matrix(s.views[0].pose), to_matrix(s.views[1].pose));
  }
  for (size_t i = 0; i < 2; ++i) {
    XrFovf const& fov = s.views[i].fov;
    eyes[i] = {vr::multiply(vr::inverse(to_matrix(s.views[i].pose)), s.seat),
               std::tan(fov.angleLeft), std::tan(fov.angleRight), std::tan(fov.angleUp),
               std::tan(fov.angleDown)};
  }
  return Step::RENDER;
}

bool VrSession::ended() const
{
  return m_impl->ended;
}

bool VrSession::worn() const
{
  return m_impl->worn();
}

void VrSession::begin_eye(int eye)
{
  glBindFramebuffer(GL_FRAMEBUFFER, m_impl->targets[static_cast<size_t>(eye)].draw_buffer);
}

void VrSession::end_eye(int eye)
{
  Impl::Target& target = m_impl->targets[static_cast<size_t>(eye)];
  auto const copy = [&](GLuint from, GLuint to) {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
    glBlitFramebuffer(0, 0, target.width, target.height, 0, 0, target.width, target.height,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
  };
  glDisable(GL_SCISSOR_TEST);
  copy(target.draw_buffer, target.resolved_buffer);

  XrSwapchainImageAcquireInfo acquire_info{};
  acquire_info.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;
  uint32_t index = 0;
  if (XR_FAILED(xrAcquireSwapchainImage(target.swapchain, &acquire_info, &index))) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return;
  }
  XrSwapchainImageWaitInfo wait_info{};
  wait_info.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
  wait_info.timeout = XR_INFINITE_DURATION;
  if (XR_SUCCEEDED(xrWaitSwapchainImage(target.swapchain, &wait_info)) &&
      index < target.images.size()) {
    glBindFramebuffer(GL_FRAMEBUFFER, target.swapchain_buffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           target.images[index].image, 0);
    glDisable(GL_FRAMEBUFFER_SRGB);
    copy(target.resolved_buffer, target.swapchain_buffer);
  }
  XrSwapchainImageReleaseInfo release_info{};
  release_info.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
  forget_gl_errors();
  xrReleaseSwapchainImage(target.swapchain, &release_info);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void VrSession::end_frame()
{
  m_impl->end(true);
}

int VrSession::width(int eye) const
{
  return m_impl->targets[static_cast<size_t>(eye)].width;
}

int VrSession::height(int eye) const
{
  return m_impl->targets[static_cast<size_t>(eye)].height;
}

void VrSession::mirror(int width, int height)
{
  if (width < 1 || height < 1) {
    return;
  }
  Impl::Target const& target = m_impl->targets[0];
  double const scale = std::max(static_cast<double>(width) / target.width,
                                static_cast<double>(height) / target.height);
  double const w = std::min(static_cast<double>(target.width), width / scale);
  double const h = std::min(static_cast<double>(target.height), height / scale);
  float const u0 = static_cast<float>((target.width - w) * 0.5 / target.width);
  float const v0 = static_cast<float>((target.height - h) * 0.5 / target.height);
  float const u1 = static_cast<float>((target.width + w) * 0.5 / target.width);
  float const v1 = static_cast<float>((target.height + h) * 0.5 / target.height);
  // Textured quad instead of glBlitFramebuffer so mirroring works when the
  // window's default framebuffer is multisampled (VR toggled on at runtime).
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, width, height);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
  glDisable(GL_FRAMEBUFFER_SRGB);
  glUseProgram(m_impl->mirror_program);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, target.resolved);
  glUniform1i(glGetUniformLocation(m_impl->mirror_program, "eye_texture"), 0);
  glUniform4f(glGetUniformLocation(m_impl->mirror_program, "uv_rect"), u0, v0, u1, v1);
  glBindVertexArray(m_impl->mirror_vao);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  glBindVertexArray(0);
}

void VrSession::recenter()
{
  m_impl->recenter = true;
}

int openvr_wear_report()
{
#if defined(FRACTALUST_OPENVR) && !defined(_WIN32)
  preload_libraries();
  vr::EVRInitError err = vr::VRInitError_None;
  vr::IVRSystem* system = vr::VR_Init(&err, vr::VRApplication_Background);
  if (err != vr::VRInitError_None || !system) {
    return 1;
  }
  unsigned char last = 0xff;
  while (getppid() != 1) {
    vr::VREvent_t event;
    while (system->PollNextEvent(&event, sizeof event)) {
      (void)event;
    }
    vr::ETrackedPropertyError error = vr::TrackedProp_Success;
    bool const has = system->GetBoolTrackedDeviceProperty(
      vr::k_unTrackedDeviceIndex_Hmd, vr::Prop_ContainsProximitySensor_Bool, &error);
    unsigned char byte = 0x01;
    if (error == vr::TrackedProp_Success && has) {
      vr::VRControllerState_t state{};
      byte |= 0x02;
      if (system->GetControllerState(vr::k_unTrackedDeviceIndex_Hmd, &state, sizeof state) &&
          (state.ulButtonPressed & vr::ButtonMaskFromId(vr::k_EButton_ProximitySensor)) != 0) {
        byte |= 0x04;
      }
    } else if (error == vr::TrackedProp_Success) {
      auto const level = system->GetTrackedDeviceActivityLevel(vr::k_unTrackedDeviceIndex_Hmd);
      if (level != vr::k_EDeviceActivityLevel_Unknown) {
        byte |= 0x08;
        if (level == vr::k_EDeviceActivityLevel_Standby) {
          byte |= 0x10;
        }
      }
    } else {
      byte = 0;
    }
    if (byte != 0 && byte != last) {
      if (write(STDOUT_FILENO, &byte, 1) != 1) {
        break;
      }
      last = byte;
    }
    usleep(20000);
  }
  vr::VR_Shutdown();
  return 0;
#else
  return 1;
#endif
}

#else // without OpenXR

struct VrSession::Impl
{
  std::string description;
};

VrSession::VrSession()
{
  throw std::runtime_error("this program was built without OpenXR");
}

VrSession::~VrSession() = default;
std::string const& VrSession::description() const { return m_impl->description; }
VrSession::Step VrSession::begin_frame(vr::Eyes&, bool) { return Step::IDLE; }
bool VrSession::worn() const { return false; }
bool VrSession::ended() const { return false; }
void VrSession::begin_eye(int) {}
void VrSession::end_eye(int) {}
void VrSession::end_frame() {}
int VrSession::width(int) const { return 0; }
int VrSession::height(int) const { return 0; }
void VrSession::mirror(int, int) {}
void VrSession::recenter() {}
int openvr_wear_report() { return 1; }

#endif
