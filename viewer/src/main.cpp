#include "filesystem.h"
#include "Logger.h"
#include "RouteViewer.h"

#include "magistral-brand.h"
#include "magistral-brand-win.h"

#include <vsg/core/Exception.h>
#include <vsgXchange/all.h>

#include <QApplication>

#ifdef _WIN32
// Иконка окна VSG (общая функция vsg для WinAPI)
#    include <vsg/platform/win32/win32_icon_helpers.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <string>

#include <crash-handler.h>

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
static void initialize_logger();

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
static void print_command_line_arguments(int argc, char* argv[]);

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
int main(int argc, char* argv[])
{
    try
    {
#ifdef _WIN32
        // Все окна комплекса MAGISTRAL — в одну группу на панели задач.
        // Вызывается до создания окон (в том числе до QApplication и окна VSG).
        // Все окна комплекса MAGISTRAL — в одну группу на панели задач Windows.
        // Вызывается до создания окон (в том числе до QApplication и окна VSG).
        setMagistralAppUserModelId();

        // Иконка на панели задач задаётся до первого окна и держится даже пока
        // окно VSG ещё не создано (загрузка моделей в фоне).
        vsg::setNotificationIcon(MAGISTRAL_ICON_ID);
#endif

        setup_crash_handler("../logs/viewer-crash.log");

        vsgXchange::init();

        initialize_logger();
        print_command_line_arguments(argc, argv);

        QApplication application(argc, argv);

        RouteViewer viewer;
        viewer.initialize(argc, argv);
        return viewer.run();
    }
    catch (const vsg::Exception& exception)
    {
        LOG_FATAL("%s", exception.message.c_str());
        return EXIT_FAILURE;
    }
    catch (const std::exception& exception)
    {
        LOG_FATAL("%s", exception.what());
        return EXIT_FAILURE;
    }
    catch (const char* exception)
    {
        LOG_FATAL("%s", exception);
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
static void initialize_logger()
{
    const FileSystem& fs = FileSystem::getInstance();

    constexpr const char* log_filename = "viewer.log";

    char log_backup[64];
    std::sprintf(log_backup, "~previous-%s", log_filename);

    const std::string new_log_file = fs.getLogsDir() + fs.separator() + log_filename;
    const std::string old_log_file = fs.getLogsDir() + fs.separator() + log_backup;

    Logger::instance().openFile(new_log_file.c_str(), old_log_file.c_str());

    LOG_INFO("================================================================================");
    LOG_INFO("Logger initialized succesfully");
}

//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
static void print_command_line_arguments(int argc, char* argv[])
{
    std::string command_line = "";
    for (int i = 0; i < argc; ++i)
    {
        command_line += " ";
        command_line += argv[i];
    }

    LOG_INFO("Process started with command line: %s", command_line.c_str());
    LOG_INFO("================================================================================");
}
