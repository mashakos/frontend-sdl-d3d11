#include "SDLRenderingWindow.h"

#include "ProjectMSDLApplication.h"
#include "ProjectMWrapper.h"

#include <Poco/Delegate.h>
#include <Poco/NotificationCenter.h>

#include <Poco/Util/Application.h>

#include <SDL2/SDL_syswm.h>

const char* SDLRenderingWindow::name() const
{
    return "SDL2 Rendering Window";
}

void SDLRenderingWindow::initialize(Poco::Util::Application& app)
{
    auto& projectMSDLApp = dynamic_cast<ProjectMSDLApplication&>(app);
    _userConfig = projectMSDLApp.UserConfiguration();
    _config = app.config().createView("window");

    if (!_renderingWindow)
    {
        CreateSDLWindow();
    }

    Poco::NotificationCenter::defaultCenter().addObserver(_updateWindowTitleObserver);

    // Observe user configuration changes (set via the settings window)
    _userConfig->propertyChanged += Poco::delegate(this, &SDLRenderingWindow::OnConfigurationPropertyChanged);
    _userConfig->propertyRemoved += Poco::delegate(this, &SDLRenderingWindow::OnConfigurationPropertyRemoved);
}

void SDLRenderingWindow::uninitialize()
{
    _userConfig->propertyRemoved -= Poco::delegate(this, &SDLRenderingWindow::OnConfigurationPropertyRemoved);
    _userConfig->propertyChanged -= Poco::delegate(this, &SDLRenderingWindow::OnConfigurationPropertyChanged);
    Poco::NotificationCenter::defaultCenter().removeObserver(_updateWindowTitleObserver);

    if (_renderingWindow)
    {
        DestroySDLWindow();
        _renderingWindow = nullptr;
    }
}

void SDLRenderingWindow::GetDrawableSize(int& width, int& height) const
{
    SDL_GetWindowSizeInPixels(_renderingWindow, &width, &height);
}

void SDLRenderingWindow::Swap() const
{
    const_cast<D3D11Presenter&>(_presenter).Present(_vsync);
}

D3D11Presenter& SDLRenderingWindow::Presenter()
{
    return _presenter;
}

void SDLRenderingWindow::ResizeSwapChain(int width, int height)
{
    if (!_presenter.Resize(width, height))
    {
        poco_error_f2(_logger, "Could not resize the swap chain to %?dx%?d.", width, height);
    }
}

void SDLRenderingWindow::BeginFrame()
{
    _presenter.BeginFrame(0.0f, 0.0f, 0.0f, 1.0f);
}

void SDLRenderingWindow::ToggleFullscreen()
{
    if (_fullscreen)
    {
        Windowed();
    }
    else
    {
        Fullscreen();
    }
}

void SDLRenderingWindow::Fullscreen()
{
    SDL_GetWindowSize(_renderingWindow, &_lastWindowWidth, &_lastWindowHeight);
    SDL_ShowCursor(false);
    if (_config->getBool("fullscreen.exclusiveMode", false))
    {
        int fullscreenWidth = _config->getInt("fullscreen.width", 0);
        int fullscreenHeight = _config->getInt("fullscreen.height", 0);
        if (fullscreenWidth > 0 && fullscreenHeight > 0)
        {
            SDL_RestoreWindow(_renderingWindow);
            SDL_SetWindowSize(_renderingWindow, fullscreenWidth, fullscreenHeight);
        }
        SDL_SetWindowFullscreen(_renderingWindow, SDL_WINDOW_FULLSCREEN);
        if (_logger.debug())
        {
            int width{0};
            int height{0};
            SDL_GetWindowSize(_renderingWindow, &width, &height);
            poco_debug_f2(_logger, "Entered exclusive fullscreen mode with actual resolution %dx%d",
                          width, height);
        }
    }
    else
    {
        SDL_SetWindowFullscreen(_renderingWindow, SDL_WINDOW_FULLSCREEN_DESKTOP);
        if (_logger.debug())
        {
            int width{0};
            int height{0};
            SDL_GetWindowSize(_renderingWindow, &width, &height);
            poco_debug_f2(_logger, "Entered fake fullscreen mode with resolution %dx%d",
                          width, height);
        }
    }

    _fullscreen = true;
}

void SDLRenderingWindow::Windowed()
{
    SDL_SetWindowFullscreen(_renderingWindow, 0);
    SDL_SetWindowBordered(_renderingWindow, _config->getBool("borderless", false) ? SDL_FALSE : SDL_TRUE);
    if (_lastWindowWidth > 0 && _lastWindowHeight > 0)
    {
        SDL_SetWindowSize(_renderingWindow, _lastWindowWidth, _lastWindowHeight);
        SDL_ShowCursor(true);

        poco_debug_f2(_logger, "Entered windowed mode with size %dx%d",
                      _lastWindowWidth, _lastWindowHeight);
    }

    _fullscreen = false;
}

void SDLRenderingWindow::ShowCursor(bool visible)
{
    SDL_ShowCursor(visible);
}

void SDLRenderingWindow::NextDisplay()
{
    auto numDisplays = SDL_GetNumVideoDisplays();

    if (numDisplays < 2)
    {
        poco_debug(_logger, "Cannot move the window anywhere.");
        return;
    }

    bool wasFullscreen{_fullscreen};
    if (_fullscreen)
    {
        poco_debug(_logger, "Leaving fullscreen before moving.");
        Windowed();
    }

    // Find current display
    auto currentDisplay = GetCurrentDisplay();

    int left;
    int top;

    SDL_GetWindowPosition(_renderingWindow, &left, &top);

    int newDisplay = (currentDisplay + 1) % numDisplays;

    poco_debug_f1(_logger, "Moving window to display %?d.", newDisplay);

    if (newDisplay != currentDisplay)
    {

        SDL_Rect oldBounds{};
        SDL_Rect newBounds;

        int leftOffset{0};
        int topOffset{0};

        SDL_GetDisplayBounds(newDisplay, &newBounds);
        if (currentDisplay >= 0)
        {
            SDL_GetDisplayBounds(currentDisplay, &oldBounds);
            leftOffset = left - oldBounds.x;
            topOffset = top - oldBounds.y;
        }

        int newLeft = newBounds.x + leftOffset;
        int newTop = newBounds.y + topOffset;

        SDL_SetWindowPosition(_renderingWindow, newLeft, newTop);

        poco_debug_f4(_logger, "Old position: X=%?d Y=%?d, new position: X=%?d Y=%?d.",
                      left, top, newLeft, newTop);
    }

    if (wasFullscreen)
    {
        poco_debug(_logger, "Was in fullscreen before moving.");
        Fullscreen();
    }
}

void SDLRenderingWindow::CreateSDLWindow()
{
    SDL_InitSubSystem(SDL_INIT_VIDEO);

    int width{_config->getInt("width", 800)};
    int height{_config->getInt("height", 600)};
    int left{_config->getInt("left", 0)};
    int top{_config->getInt("top", 0)};
    bool positionOverridden = _config->getBool("overridePosition", false);

    if (!positionOverridden)
    {
        left = SDL_WINDOWPOS_UNDEFINED;
        top = SDL_WINDOWPOS_UNDEFINED;
    }

    auto display = _config->getInt("monitor", 0);
    if (display > 0)
    {
        poco_debug_f1(_logger, "User requested to place window on monitor %?d.", display);
        auto numDisplays = SDL_GetNumVideoDisplays();
        if (display > numDisplays)
        {
            display = numDisplays;
        }

        SDL_Rect bounds;
        SDL_GetDisplayBounds(display - 1, &bounds);

        if (positionOverridden)
        {
            left += bounds.x;
            top += bounds.y;
        }
        else
        {
            left = bounds.x;
            top = bounds.y;
        }

        poco_debug_f3(_logger, "Creating window on monitor %?d at X=%?d Y=%?d.", display, left, top);
    }

    // No OpenGL: the window is a plain Win32 window, Direct3D 11 renders into a DXGI swap chain on its HWND.
    _renderingWindow = SDL_CreateWindow("projectM", left, top, width, height,
                                        SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!_renderingWindow)
    {
        auto errorMessage = "Could not create SDL rendering window. Error: " + std::string(SDL_GetError());
        poco_fatal(_logger, errorMessage);
        throw Poco::Exception(errorMessage);
    }

    SDL_SysWMinfo windowInfo;
    SDL_VERSION(&windowInfo.version);
    if (!SDL_GetWindowWMInfo(_renderingWindow, &windowInfo) || windowInfo.subsystem != SDL_SYSWM_WINDOWS)
    {
        auto errorMessage = "Could not get the native window handle. Error: " + std::string(SDL_GetError());
        poco_fatal(_logger, errorMessage);
        throw Poco::Exception(errorMessage);
    }

    int drawableWidth{0};
    int drawableHeight{0};
    SDL_GetWindowSizeInPixels(_renderingWindow, &drawableWidth, &drawableHeight);

    std::string graphicsError;
    if (!_presenter.Create(windowInfo.info.win.window, drawableWidth, drawableHeight, _config->getBool("d3dDebugLayer", false), graphicsError))
    {
        auto errorMessage = "Could not create the Direct3D 11 rendering device. " + graphicsError;
        poco_fatal(_logger, errorMessage);
        throw Poco::Exception(errorMessage);
    }

    SDL_SetWindowTitle(_renderingWindow, "projectM");
    UpdateSwapInterval();

    if (_config->getBool("fullscreen", false))
    {
        Fullscreen();
    }
    else
    {
        Windowed();
    }

    if (_logger.debug())
    {
        DumpGraphicsInfo();
    }
}

void SDLRenderingWindow::DestroySDLWindow()
{
    poco_debug(_logger, "Closing rendering window and destroying the Direct3D 11 device.");

    _presenter.Destroy();

    SDL_DestroyWindow(_renderingWindow);
    _renderingWindow = nullptr;

    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

void SDLRenderingWindow::DumpGraphicsInfo()
{
    poco_debug_f1(_logger, "- Adapter: %s", _presenter.AdapterDescription());
    poco_debug_f1(_logger, "- Direct3D feature level: 0x%?x", static_cast<unsigned int>(_presenter.FeatureLevel()));
    poco_debug_f1(_logger, "- Direct3D debug layer: %s", std::string(_presenter.DebugLayerActive() ? "active" : "off"));
}

int SDLRenderingWindow::GetCurrentDisplay()
{
    int left;
    int top;

    SDL_GetWindowPosition(_renderingWindow, &left, &top);

    auto numDisplays = SDL_GetNumVideoDisplays();

    poco_debug_f1(_logger, "Displays available: %?d.", numDisplays);
    poco_debug_f2(_logger, "Window position is X=%?d Y=%?d", left, top);

    // Find current display
    int currentDisplay{-1};
    for (int display = 0; display < numDisplays; display++)
    {
        SDL_Rect bounds;
        SDL_GetDisplayBounds(display, &bounds);

        poco_debug_f1(_logger, "Bounds for display %?d:", display);
        poco_debug_f4(_logger, "    X=%?d Y=%?d W=%?d H=%?d", bounds.x, bounds.y, bounds.w, bounds.h);

        // Need to add 1 to left and top, as some window managers will screw up here.
        if (left + 1 >= bounds.x && left + 1 < bounds.x + bounds.w && top + 1 >= bounds.y && top + 1 < bounds.y + bounds.h)
        {
            poco_debug_f1(_logger, "Window is currently on display %?d.", display);
            currentDisplay = display;
            break;
        }
    }

    return currentDisplay;
}

void SDLRenderingWindow::GetWindowSize(int& width, int& height)
{
    SDL_GetWindowSize(_renderingWindow, &width, &height);
}

void SDLRenderingWindow::GetWindowPosition(int& left, int& top, bool relative)
{
    SDL_GetWindowPosition(_renderingWindow, &left, &top);
    if (!relative)
    {
        return;
    }

    SDL_Rect bounds;
    SDL_GetDisplayBounds(GetCurrentDisplay(), &bounds);

    left -= bounds.x;
    top -= bounds.y;
}

SDL_Window* SDLRenderingWindow::GetRenderingWindow() const
{
    return _renderingWindow;
}

void SDLRenderingWindow::UpdateWindowTitleNotificationHandler(POCO_UNUSED const Poco::AutoPtr<UpdateWindowTitleNotification>& notification)
{
    UpdateWindowTitle();
}

void SDLRenderingWindow::UpdateWindowTitle()
{
    std::string newTitle = "projectM";

    if (_config->getBool("displayPresetNameInTitle", true))
    {
        auto& app = Poco::Util::Application::instance();
        auto& projectMWrapper = app.getSubsystem<ProjectMWrapper>();

        auto presetName = projectm_playlist_item(projectMWrapper.Playlist(), projectm_playlist_get_position(projectMWrapper.Playlist()));

        if (presetName)
        {
            Poco::Path presetFile(presetName);
            projectm_playlist_free_string(presetName);

            newTitle += " ➫ " + presetFile.getBaseName();
        }

        if (projectm_get_preset_locked(projectMWrapper.ProjectM()))
        {
            newTitle += " [locked]";
        }
    }

    SDL_SetWindowTitle(_renderingWindow, newTitle.c_str());
}

void SDLRenderingWindow::UpdateSwapInterval()
{
    // DXGI has no adaptive vsync; "adaptiveVerticalSync" is treated like plain vsync.
    _vsync = _config->getBool("waitForVerticalSync", true);
}

void SDLRenderingWindow::OnConfigurationPropertyChanged(const Poco::Util::AbstractConfiguration::KeyValue& property)
{
    OnConfigurationPropertyRemoved(property.key());
}

void SDLRenderingWindow::OnConfigurationPropertyRemoved(const std::string& key)
{
    if (!_renderingWindow)
    {
        return;
    }

    if (key == "window.waitForVerticalSync" || key == "window.adaptiveVerticalSync")
    {
        UpdateSwapInterval();
    }

    if (key == "window.borderless")
    {
        SDL_SetWindowBordered(_renderingWindow, _config->getBool("borderless", false) ? SDL_FALSE : SDL_TRUE);
    }

    if (key == "window.displayPresetNameInTitle")
    {
        UpdateWindowTitle();
    }
}
