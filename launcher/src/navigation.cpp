#include "mainwindow.h"
#include "ui_mainwindow.h"
#include <QButtonGroup>
#include <QPainter>
#include <QPolygon>
#include <QTabBar>

namespace {
QIcon navigationIcon(int page)
{
    QPixmap pix(40,40);
    pix.setDevicePixelRatio(2);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor("#CBD5E1"),1.6,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    switch (page)
    {
    case 0:
        p.drawPolyline(QPolygon{{2,9},{10,2},{18,9}});
        p.drawPolyline(QPolygon{{4,8},{4,17},{8,17},{8,12},{12,12},{12,17},{16,17},{16,8}});
        break;
    case 1:
        p.drawEllipse(QPoint(10,6),3,3);
        p.drawArc(3,12,14,10,0,180*16);
        break;
    case 2:
        for (int y : {5,10,15})
        {
            int x = y==10 ? 13 : 7;
            p.drawLine(2,y,x-2,y);
            p.drawEllipse(QPoint(x,y),2,2);
            p.drawLine(x+2,y,18,y);
        }
    }
    p.end();
    return QIcon(pix);
}
}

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
            min-height:42px; max-height:42px; padding:0 14px; border-radius:10px; font:600 15px "Segoe UI";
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
        QPushButton#pbProfileLaunchTrip, QSlider::sub-page:horizontal,
        QSlider::handle:horizontal, QCheckBox::indicator:checked { background:#2563EB; border-color:#2563EB; }
        QPushButton#pbProfileLaunchTrip:hover { background:#1D4ED8; }
        QMenu::item { padding:8px 16px; }
    )"));
    ui->headerBar->hide();
    ui->twMain->tabBar()->hide();
    ui->rootLayout->setDirection(QBoxLayout::LeftToRight);
    ui->rootLayout->setContentsMargins(12,12,12,12);
    ui->rootLayout->setSpacing(12);
    ui->tab_local_server->setAutoFillBackground(false);
    ui->tab_profile->setAutoFillBackground(false);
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

    ui->twMain->setTabText(0, tr("Главная"));
    auto *group = new QButtonGroup(side);
    for (auto *tab : {ui->tab_local_server, ui->tab_profile, ui->tab_settings})
    {
        const int index = ui->twMain->indexOf(tab);
        auto *button = new QPushButton(ui->twMain->tabText(index));
        button->setIcon(navigationIcon(group->buttons().size()));
        button->setIconSize(QSize(20,20));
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
