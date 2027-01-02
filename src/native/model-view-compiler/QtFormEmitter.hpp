// Copyright PipeLang contributors. SPDX-License-Identifier: Apache-2.0
#pragma once

#include "FormEmitter.hpp"

namespace pipelang::model_view::forms {

// Emit only checked color values. User strings are always plain widget text.
inline std::string qtStyle(const styles::ResolvedStyle &style)
{
    const auto color = [&](const char *role) { return style.properties.at(role).color.substr(0, 7); };
    const auto background = color("background");
    const auto text = color("text");
    const auto accent = color("focus");
    const auto border = color("border");
    const auto actionFill = color(styles::binding(style.actionFill).name);
    const auto actionText = color(styles::binding(style.actionText).name);
    return "QWidget[pipeForm=true] { background:" + background + "; }"
        "QLabel, QCheckBox { color:" + text + "; }"
        "QLineEdit { color:" + text + "; background:" + color("field") + "; border:1px solid " + border + "; padding:5px; }"
        "QLineEdit:focus { border:3px solid " + accent + "; padding:3px; }"
        "QCheckBox::indicator { width:18px; height:18px; border:2px solid " + border + "; background:" + background + "; }"
        "QCheckBox::indicator:checked { background:" + accent + "; }"
        "QCheckBox:focus { color:" + accent + "; text-decoration:underline; }"
        "QPushButton { background:" + actionFill + "; color:" + actionText + "; border:0; font-weight:bold; }"
        "QPushButton[secondary=true] { background:" + color("control") + "; color:" + text + "; }"
        "QPushButton[jump=true] { background:" + background + "; color:" + accent + "; text-decoration:underline; }"
        "QPushButton:focus { border:3px solid " + text + "; }"
        "QPushButton:pressed { background:" + border + "; }";
}

inline std::string qtHeader(const View &view, Literal quote)
{
    const auto plan = layout(view);
    const auto &controls = plan.controls;
    const auto adapter = view.name + "Adapter";
    const auto &first = controls.front();
    const auto title = first.kind == "Label" && !first.label.empty() ? first.label : "PipeView";
    std::ostringstream out;
    out << "#pragma once\n#include " << quote(view.modelHeader) << R"cpp(
#if defined(__APPLE__) && defined(__aarch64__)
#include <arm_acle.h>
#endif
#include <QApplication>
#include <QCheckBox>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QBoxLayout>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QWidget>

)cpp";
    out << "namespace " << view.nameSpace << " {\nclass " << adapter << " final : public QScrollArea {\n"
        << "    " << view.model << " &model_;\n";
    out << "    QWidget *content_ = new QWidget;\n    QList<QBoxLayout *> rows_;\n"
        << "    static constexpr int stackWidth = " << plan.stackWidth + 64 << ";\n";
    std::ostringstream construct;
    std::ostringstream connect;
    std::ostringstream refresh;
    std::vector<size_t> parents;
    size_t nextGroup = 0;
    for (size_t i = 0; i < controls.size(); ++i) {
        while (!parents.empty() && plan.groups[parents.back()].end == i)
            parents.pop_back();
        while (nextGroup < plan.groups.size() && plan.groups[nextGroup].first == i) {
            const auto &group = plan.groups[nextGroup];
            const auto name = "group" + std::to_string(nextGroup);
            construct << "        auto *" << name << " = new "
                      << (group.horizontal ? "QHBoxLayout" : "QVBoxLayout")
                      << (parents.empty() ? "(content_);\n" : "();\n")
                      << "        " << name << "->setSpacing(" << (group.horizontal ? 16 : 24) << ");\n"
                      << "        " << name << "->setAlignment(Qt::AlignTop);\n";
            if (group.horizontal)
                construct << "        rows_.append(" << name << ");\n";
            if (parents.empty())
                construct << "        " << name << "->setContentsMargins(32, 14, 32, 10);\n";
            else
                construct << "        group" << parents.back() << "->addLayout(" << name << ", "
                          << (plan.groups[parents.back()].horizontal ? 1 : 0) << ");\n";
            parents.push_back(nextGroup++);
        }
        const auto parent = "group" + std::to_string(parents.back());
        const int stretch = plan.groups[parents.back()].horizontal ? 1 : 0;
        const auto &node = controls[i];
        const auto field = "control" + std::to_string(i);
        std::string type = "QPushButton";
        if (node.kind == "TextField")
            type = "QLineEdit";
        else if (node.kind == "Toggle")
            type = "QCheckBox";
        else if (node.kind == "Label")
            type = "QLabel";
        out << "    " << type << " *" << field << ";\n";
        const auto label = "QString::fromUtf8(" + quote(node.label) + ")";
        construct << "        " << field << " = new " << type << "(content_);\n"
                  << "        " << field << "->setObjectName(QString::fromUtf8(" << quote(node.identity) << "));\n"
                  << "        " << field << "->setAccessibleName(" << label << ");\n";
        if (node.kind == "TextField") {
            construct << "        auto *editor" << i << " = new QVBoxLayout();\n"
                      << "        editor" << i << "->setSpacing(0);\n"
                      << "        editor" << i << "->setAlignment(Qt::AlignTop);\n"
                      << "        " << parent << "->addLayout(editor" << i << ", " << stretch << ");\n"
                      << "        auto *caption" << i << " = new QLabel(content_);\n"
                      << "        caption" << i << "->setTextFormat(Qt::PlainText);\n"
                      << "        caption" << i << "->setText(" << label << ".replace('&', \"&&\"));\n"
                      << "        caption" << i << "->setBuddy(" << field << ");\n"
                      << "        caption" << i << "->setFixedHeight(16);\n"
                      << "        caption" << i << "->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);\n"
                      << "        editor" << i << "->addWidget(caption" << i << ");\n"
                      << "        " << field << "->setFixedHeight(32);\n"
                      << "        " << field << "->setMaxLength(" << node.maxLength << ");\n"
                      << "        " << field << "->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral(\"[ -~]*\")), " << field << "));\n";
            refresh << "        const auto text" << i << " = QString::fromStdString(" << node.value.expression << ");\n"
                    << "        if (" << field << "->text() != text" << i << ")\n"
                    << "            " << field << "->setText(text" << i << ");\n";
            connect << "        connect(" << field << ", &QLineEdit::textEdited, this, [this](const QString &text) {\n"
                    << "            apply(model_." << node.action.method << "(text.toStdString()).is_success());\n        });\n";
        } else {
            construct << "        " << field << "->setFixedHeight(48);\n";
            if (node.kind == "Label") {
                construct << "        " << field << "->setTextFormat(Qt::PlainText);\n";
                if (node.label.empty())
                    refresh << "        " << field << "->setText(QString::fromStdString(" << node.value.expression << "));\n";
                else
                    construct << "        " << field << "->setText(" << label << ");\n";
            } else {
                construct << "        " << field << "->setText(" << label << ".replace('&', \"&&\"));\n"
                          << "        " << field << "->setFocusPolicy(Qt::StrongFocus);\n";
                if (node.kind == "Toggle") {
                    refresh << "        {\n"
                            << "            const QSignalBlocker blocker(" << field << ");\n"
                            << "            " << field << "->setChecked(" << node.value.expression << ");\n"
                            << "        }\n";
                    connect << "        connect(" << field << ", &QCheckBox::toggled, this, [this](bool checked) {\n"
                            << "            apply(model_." << node.action.method << "(checked).is_success());\n        });\n";
                } else {
                    connect << "        connect(" << field << ", &QPushButton::clicked, this, [this] {\n";
                    if (node.kind == "Link") {
                        const auto target = std::find_if(controls.begin(), controls.end(), [&](const Node &other) {
                            return other.identity == node.target;
                        });
                        construct << "        " << field << "->setProperty(\"jump\", true);\n";
                        connect << "            control" << target - controls.begin() << "->setFocus(Qt::ShortcutFocusReason);\n";
                    } else {
                        if (node.secondary)
                            construct << "        " << field << "->setProperty(\"secondary\", true);\n";
                        connect << "            apply(model_." << node.action.method << "().is_success());\n";
                    }
                    connect << "        });\n";
                }
            }
        }
        construct << "        " << field << "->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);\n";
        if (node.kind == "TextField")
            construct << "        editor" << i << "->addWidget(" << field << ");\n";
        else
            construct << "        " << parent << "->addWidget(" << field << ", " << stretch << ");\n";
    }
    out << R"cpp(
    void resizeEvent(QResizeEvent *event) override
    {
        QScrollArea::resizeEvent(event);
        if (!widget())
            return;
        const bool stacked = width() < stackWidth;
        for (auto *row : rows_) {
            row->setDirection(stacked ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
            row->setSpacing(stacked ? 24 : 16);
            for (int i = 0; i < row->count(); ++i)
                row->setStretch(i, stacked ? 0 : 1);
        }
        content_->layout()->activate();
        content_->setMinimumHeight(content_->layout()->sizeHint().height());
        reveal(focusWidget());
    }

    void reveal(QWidget *field)
    {
        if (!field || !content_->isAncestorOf(field))
            return;
        ensureWidgetVisible(field, 0, 16);
        // QLineEdit exposes a cursor rectangle. Include the caption above it.
        if (qobject_cast<QLineEdit *>(field)) {
            const int top = field->mapTo(content_, QPoint()).y() - 24;
            if (verticalScrollBar()->value() > top)
                verticalScrollBar()->setValue(top);
        }
    }

    void apply(bool success)
    {
        refresh();
        if (!success) {
            setEnabled(false);
            setAccessibleDescription(QStringLiteral("Model action failed"));
        }
    }

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::FocusIn)
            reveal(qobject_cast<QWidget *>(object));
        auto *button = qobject_cast<QPushButton *>(object);
        if (button && event->type() == QEvent::KeyPress) {
            auto *key = static_cast<QKeyEvent *>(event);
            if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
                if (!key->isAutoRepeat())
                    button->click();
                return true;
            }
        }
        return QScrollArea::eventFilter(object, event);
    }

public:
)cpp";
    out << "    explicit " << adapter << "(" << view.model << " &model, QWidget *parent = nullptr)\n"
        << "        : QScrollArea(parent), model_(model)\n    {\n"
        << "        setWindowTitle(QString::fromUtf8(" << quote(title) << "));\n"
        << R"cpp(        setFrameShape(QFrame::NoFrame);
        setFocusPolicy(Qt::NoFocus);
        setWidgetResizable(true);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        content_->setProperty("pipeForm", true);
        content_->setAttribute(Qt::WA_StyledBackground);
)cpp" << construct.str() << connect.str() << R"cpp(        setWidget(content_);
        for (auto *child : content_->findChildren<QWidget *>())
            child->installEventFilter(this);
        refresh();
        setDark(false);
    }

    QSize sizeHint() const override
    {
        return QSize(540, content_->layout()->sizeHint().height());
    }

    void refresh()
    {
        [[maybe_unused]] const auto snapshot = model_.snapshot();
)cpp" << refresh.str() << R"cpp(    }

    void setDark(bool dark)
    {
)cpp";
    if (view.theme)
        out << "        setStyleSheet(QString::fromLatin1(dark ? " << quote(qtStyle(view.theme->dark))
            << " : " << quote(qtStyle(view.theme->light)) << "));\n";
    else
        out << "        (void)dark;\n";
    out << "    }\n};\n}\n";
    out << R"cpp(
#ifdef PIPELANG_QT_FORM_MAIN
#include <QShortcut>
#include <QStyleHints>
#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>

class PipeViewAppearance final : public QObject {
    Q_OBJECT
    unsigned preference_ = 0;
public:
)cpp";
    out << "    " << view.nameSpace << "::" << adapter << " &window;\n"
        << "    explicit PipeViewAppearance(" << view.nameSpace << "::" << adapter << " &form) : window(form) {}\n";
    out << R"cpp(
    void follow()
    {
        const auto service = QStringLiteral("org.freedesktop.portal.Desktop");
        const auto path = QStringLiteral("/org/freedesktop/portal/desktop");
        const auto interface = QStringLiteral("org.freedesktop.portal.Settings");
        auto bus = QDBusConnection::sessionBus();
        bus.connect(service, path, interface, QStringLiteral("SettingChanged"), this,
                    SLOT(changed(QString,QString,QDBusVariant)));
        QDBusInterface settings(service, path, interface, bus);
        settings.setTimeout(350);
        QDBusReply<QDBusVariant> reply = settings.call(QStringLiteral("Read"),
            QStringLiteral("org.freedesktop.appearance"), QStringLiteral("color-scheme"));
        if (reply.isValid()) {
            // Older Settings.Read implementations wrap the result twice.
            auto value = reply.value().variant();
            if (value.userType() == qMetaTypeId<QDBusVariant>())
                value = value.value<QDBusVariant>().variant();
            preference_ = value.toUInt();
        }
        updateTheme();
    }

    void updateTheme()
    {
        const bool systemDark = QApplication::palette().window().color().lightness() < 128;
        window.setDark(preference_ == 1 || (preference_ != 2 && systemDark));
    }

public Q_SLOTS:
    void changed(const QString &group, const QString &key, const QDBusVariant &value)
    {
        if (group == QStringLiteral("org.freedesktop.appearance") && key == QStringLiteral("color-scheme")) {
            preference_ = value.variant().toUInt();
            updateTheme();
        }
    }
};
#endif

#ifndef Q_MOC_RUN
#ifdef PIPELANG_QT_ENTRY
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
)cpp";
    out << "    " << view.nameSpace << "::" << view.model << " model;\n"
        << "    " << view.nameSpace << "::" << adapter << " window(model);\n";
    out << R"cpp(#ifdef Q_OS_LINUX
    PipeViewAppearance appearance(window);
#endif
    const auto arguments = app.arguments();
    if (arguments.size() == 1 || (arguments.size() == 2 && arguments[1] == "--theme=system")) {
#ifdef Q_OS_LINUX
        appearance.follow();
#elif QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        auto follow = [&window](Qt::ColorScheme scheme) {
            window.setDark(scheme == Qt::ColorScheme::Dark ||
                (scheme == Qt::ColorScheme::Unknown && QApplication::palette().window().color().lightness() < 128));
        };
        QObject::connect(app.styleHints(), &QStyleHints::colorSchemeChanged, &window, follow);
        follow(app.styleHints()->colorScheme());
#else
        window.setDark(QApplication::palette().window().color().lightness() < 128);
#endif
    } else if (arguments.size() == 2 && (arguments[1] == "--theme=light" || arguments[1] == "--theme=dark")) {
        window.setDark(arguments[1] == "--theme=dark");
    } else {
        return 2;
    }
    QShortcut escape(QKeySequence(Qt::Key_Escape), &window);
    QObject::connect(&escape, &QShortcut::activated, &window, &QWidget::close);
    window.resize(540, window.sizeHint().height());
    window.show();
    return app.exec();
}
#endif
#endif
#endif
)cpp";
    return out.str();
}

}
