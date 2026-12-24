//------------------------------------------------------------------------------
//
//      Main train simulation program
//      (c) maisvendoo, 01/09/2018
//      Devloper: Dmitry Pritykin
//
//------------------------------------------------------------------------------
/*!
 * \file
 * \brief Main train simulation program
 * \copyright maisvendoo
 * \author Dmitry Pritykin
 * \date 01/09/2018
 */

#include    <main.h>
#include    "magistral-brand-win.h"
#include    <crash-handler.h>
#include    <sim-journal.h>

/*!
 * \fn
 * \brief Program entry point
 */
//------------------------------------------------------------------------------
//
//------------------------------------------------------------------------------
int main(int argc, char *argv[])
{
    // Та же группа на панели задач Windows, что у лаунчера/viewer
    setMagistralAppUserModelId();

    setup_crash_handler("../logs/simulator-crash.log");
    init_journal();

    AppCore app(argc, argv);

    if (!app.init())
        return -1;
    else
        return app.exec();
}
