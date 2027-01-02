#include "mainwindow.h"
#include "ui_mainwindow.h"
#include <QButtonGroup>
#include <QDesktopServices>
#include <QDir>
#include <QTabBar>
#include <QUrl>

void MainWindow::setupNavigation()
{
    setStyleSheet(styleSheet() + QStringLiteral(R"(
        QMainWindow, QWidget#centralWidget, QTabWidget#twMain::pane {
            background:#111215; border:none; padding:0;
        }
        QWidget#centralWidget { color:#F3F4F6; font:14px "Segoe UI"; }
        QFrame#sidebar, QFrame[card="true"], QFrame#profileCandidateCard,
        QFrame#profileGradeCard, QFrame#profileJournalCard, QWidget#tab_settings QGroupBox {
            background:#18191D; border:1px solid #26282F; border-radius:15px;
        }
        QFrame#sidebar QLabel, QFrame[card="true"] QLabel, QLabel[field="true"] {
            color:#9CA3AF; background:transparent; border:none; padding:0;
        }
        QFrame#sidebar QLabel#brand, QFrame[card="true"] QLabel#heading {
            color:#F3F4F6; font-size:19px; font-weight:700;
        }
        QFrame#sidebar QPushButton {
            color:#9CA3AF; text-align:left; background:transparent; border:none;
            padding:0 14px; border-radius:10px; font:600 15px "Segoe UI";
        }
        QFrame#sidebar QPushButton:hover, QFrame#sidebar QPushButton:checked {
            background:#252830; color:#F3F4F6;
        }
        QFrame#sidebar QLabel#badge {
            color:#86EFAC; background:#183328; padding:6px 10px; border-radius:8px;
        }
        QFrame[card="true"] QPushButton, QMenu {
            color:#F3F4F6; background:#252830; border:1px solid #343741;
            border-radius:10px; padding:8px 14px;
        }
        QFrame[card="true"] QPushButton:hover, QMenu::item:selected { background:#343741; }
        QMenu::item { padding:8px 16px; }
    )"));
    ui->headerBar->hide();
    ui->twMain->tabBar()->hide();
    ui->rootLayout->setDirection(QBoxLayout::LeftToRight);
    ui->rootLayout->setContentsMargins(12,12,12,12);
    ui->rootLayout->setSpacing(12);
    auto *side = new QFrame;
    side->setObjectName("sidebar");
    side->setFixedWidth(210);
    ui->rootLayout->insertWidget(0, side);
    auto *nav = new QVBoxLayout(side);
    nav->setContentsMargins(12,24,12,18);
    nav->setSpacing(6);
    auto *brand = new QLabel(tr("МАГИСТРАЛЬ"));
    brand->setObjectName("brand");
    nav->addWidget(brand, 0, Qt::AlignHCenter);
    nav->addSpacing(22);

    auto page = [this](const QString &title) {
        auto *body = new QWidget;
        auto *column = new QVBoxLayout(body);
        column->setContentsMargins(0,0,0,0);
        column->setSpacing(12);
        ui->twMain->addTab(body, title);
        return column;
    };
    auto card = [](QVBoxLayout *column, const QString &title, const QString &description) {
        auto *frame = new QFrame;
        frame->setProperty("card", true);
        auto *row = new QHBoxLayout(frame);
        row->setContentsMargins(24,22,24,22);
        auto *text = new QVBoxLayout;
        auto *heading = new QLabel(title);
        heading->setObjectName("heading");
        text->addWidget(heading);
        auto *note = new QLabel(description);
        note->setWordWrap(true);
        text->addWidget(note);
        row->addLayout(text, 1);
        column->addWidget(frame);
        return row;
    };
    auto *ai = page(tr("ИИ и ВК"));
    auto *radio = card(ai, tr("ИИ-инструктор и ДСП"),
        tr("Рация включается при запуске рейса. После остановки инструктор добавит разбор в журнал профиля."));
    auto *open = new QPushButton(tr("Открыть папку ИИ"));
    radio->addWidget(open);
    connect(open, &QPushButton::clicked, this, [this] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(radioAIDir()));
    });
    auto *vk = card(ai, tr("ВКонтакте"), tr("Управление привязкой профиля курсанта к ВК."));
    auto *link = new QPushButton;
    vk->addWidget(link);
    connect(link, &QPushButton::clicked, vkLinkButton, &QPushButton::click);
    auto sync = [this,link] {
        link->setText(vkLinkButton->text());
        link->setEnabled(vkLinkButton->isEnabled());
    };
    connect(&vkLinkTimer, &QTimer::timeout, link, sync);
    sync();
    ai->addStretch();
    auto *keys = page(tr("Клавиши"));
    card(keys, tr("Q    Инструктор"), tr("Удерживайте Q, пока задаёте вопрос. Отпустите для передачи."));
    card(keys, tr("E    Дежурный по станции"), tr("Удерживайте E для вызова ДСП. После передачи дождитесь разрешения на движение."));
    keys->addStretch();

    ui->twMain->setTabText(0, tr("Главная"));
    auto *group = new QButtonGroup(side);
    for (auto *tab : {ui->tab_local_server, ui->tab_profile, ai->parentWidget(),
                      keys->parentWidget(), ui->tab_settings})
    {
        const int index = ui->twMain->indexOf(tab);
        auto *button = new QPushButton(ui->twMain->tabText(index));
        button->setFixedHeight(42);
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        nav->addWidget(button);
        group->addButton(button, index);
        button->setChecked(index == ui->twMain->currentIndex());
    }
    connect(group, &QButtonGroup::idClicked, ui->twMain, &QTabWidget::setCurrentIndex);
    connect(ui->twMain, &QTabWidget::currentChanged, group, [group](int index) {
        if (auto *button = group->button(index)) button->setChecked(true);
    });
    nav->addStretch();
    auto *badge = new QLabel(tr("●  Лаунчер запущен"));
    badge->setObjectName("badge");
    nav->addWidget(badge, 0, Qt::AlignLeft);
}
