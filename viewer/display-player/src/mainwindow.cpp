#include    "mainwindow.h"

#include    <core/load_module.h>

#include    <QVBoxLayout>
#include    <QFile>
#include    <QImage>
#include    <QPainter>
#include    <QTextStream>
#include    <QTimer>
#include    <QCoreApplication>
#include    <QDir>
#include    <vector>
#include    <functional>
#include    <QWidget>

MainWindow::MainWindow(QString& module_path, QString& config_path, QWidget* parent) : QWidget(parent)
{
    display = LOAD_MODULE(AbstractDisplay, module_path);
    if (!display)
    {
        return;
    }

    display->setConfigDir(config_path);

    if (qEnvironmentVariableIsSet("RRS_DISPLAY_ANIM"))
    {
        display->setAnimationSignalID(qEnvironmentVariableIntValue("RRS_DISPLAY_ANIM"));
    }
    display->init();

    this->setWindowFlags(Qt::FramelessWindowHint);
    this->resize(display->size());

    this->setAutoFillBackground(true);
    this->setPalette(QPalette(QColor(255, 255, 255)));

    QLayout *layout = new QVBoxLayout(this);
    layout->setSpacing(0);
    layout->addWidget(display);
    layout->setContentsMargins(0, 0, 0, 0);
    this->setLayout(layout);

    // Отладка дисплеев: подача тестовых сигналов из файла и сохранение
    // кадра в PNG. Выполняется после показа окна, когда виджет уже
    // отполирован и дочерние элементы готовы к отрисовке.
    if (qEnvironmentVariableIsSet("RRS_DISPLAY_SIGNALS"))
    {
        QTimer::singleShot(1200, this, [this]()
        {
            const QString log_path = QDir(QDir::tempPath()).absoluteFilePath(
                QStringLiteral("magistral_display_player_log.txt"));
            QFile log_file(log_path);
            log_file.open(QIODevice::WriteOnly | QIODevice::Truncate);
            QTextStream log_stream(&log_file);

            QFile sig_file(qEnvironmentVariable("RRS_DISPLAY_SIGNALS"));
            if (!sig_file.open(QIODevice::ReadOnly | QIODevice::Text))
            {
                log_stream << "signals file open failed\n";
                return;
            }

            QTextStream ts(&sig_file);
            std::vector<float> test_signals;
            while (!ts.atEnd())
            {
                float v = 0.0f;
                ts >> v;
                if (ts.status() == QTextStream::Ok) test_signals.push_back(v);
                else break;
            }

            log_stream << "signals read: " << test_signals.size() << "\n";
            display->setInputSignals(test_signals);
            for (int i = 0; i < 5; ++i) display->update(0.2 * i, 0.2);

            if (qEnvironmentVariableIsSet("RRS_DISPLAY_PNG"))
            {
                QImage img(display->size(), QImage::Format_RGBA8888_Premultiplied);
                img.fill(Qt::black);
                {
                    QPainter painter(&img);
                    display->render(&painter);
                }
                log_stream << "display size: " << display->size().width() << "x" << display->size().height() << "\n";
                log_stream << "visible: " << display->isVisible() << " repaint: " << display->isRepaint() << "\n";
                log_stream << "children: " << display->children().size() << "\n";
            std::function<void(QWidget *, int)> dump_tree = [&](QWidget *w, int depth)
            {
                QByteArray pad(depth * 2, ' ');
                log_stream << pad << w->metaObject()->className()
                           << " geom=" << w->geometry().x() << "," << w->geometry().y()
                           << "," << w->geometry().width() << "x" << w->geometry().height()
                           << " vis=" << w->isVisible()
                           << " hidden=" << w->isHidden()
                           << " autoFill=" << w->autoFillBackground()
                           << "\n";
                for (QObject *child : w->children())
                {
                    if (auto cw = qobject_cast<QWidget *>(child))
                    {
                        dump_tree(cw, depth + 1);
                    }
                }
            };
            dump_tree(display, 0);
                log_stream << "save: " << img.save(qEnvironmentVariable("RRS_DISPLAY_PNG")) << "\n";
                log_stream.flush();
            }

            if (qEnvironmentVariableIsSet("RRS_DISPLAY_EXIT"))
            {
                QTimer::singleShot(0, qApp, &QCoreApplication::quit);
            }
        });
    }
}
