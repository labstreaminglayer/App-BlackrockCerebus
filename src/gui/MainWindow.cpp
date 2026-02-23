/**
 * @file MainWindow.cpp
 * @brief Main window implementation for BlackrockOutlet GUI
 */

#include "MainWindow.hpp"
#include "ui_MainWindow.h"

#include <blackrock/Config.hpp>
#include <blackrock/Device.hpp>
#include <blackrock/StreamThread.hpp>

#include <QCloseEvent>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QStandardPaths>

#include <lsl_cpp.h>

MainWindow::MainWindow(const QString& config_file, QWidget* parent)
    : QMainWindow(parent)
    , ui_(std::make_unique<Ui::MainWindow>())
{
    ui_->setupUi(this);

    // Connect signals
    connect(ui_->linkButton, &QPushButton::clicked, this, &MainWindow::onLinkButtonClicked);
    connect(ui_->combo_device_type, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MainWindow::onDeviceTypeChanged);
    connect(ui_->btn_browse_ccf, &QPushButton::clicked, this, &MainWindow::onBrowseCCF);
    connect(ui_->actionLoad_Configuration, &QAction::triggered, this, &MainWindow::onLoadConfig);
    connect(ui_->actionSave_Configuration, &QAction::triggered, this, &MainWindow::onSaveConfig);
    connect(ui_->actionQuit, &QAction::triggered, this, &QMainWindow::close);
    connect(ui_->actionAbout, &QAction::triggered, this, &MainWindow::onAbout);

    // Auto-check heartbeat when "None (heartbeat only)" is selected
    connect(ui_->combo_group, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, [this](int index) {
        if (index == 7) {
            ui_->check_heartbeat->setChecked(true);
        }
    });

    // Initial visibility of custom address/port
    onDeviceTypeChanged(ui_->combo_device_type->currentIndex());

    // Load configuration
    QString cfg_path = config_file.isEmpty() ? findDefaultConfigFile() : config_file;
    if (!cfg_path.isEmpty()) {
        loadConfig(cfg_path);
    }
}

MainWindow::~MainWindow() {
    if (stream_) stream_->stop();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (stream_ && stream_->isRunning()) {
        auto result = QMessageBox::question(
            this, "Streaming Active",
            "Streaming is still active. Stop and quit?",
            QMessageBox::Yes | QMessageBox::No
        );
        if (result == QMessageBox::No) {
            event->ignore();
            return;
        }
        stream_->stop();
    }
    event->accept();
}

void MainWindow::onLinkButtonClicked() {
    if (stream_ && stream_->isRunning()) {
        stream_->stop();
        stream_.reset();
        setStreaming(false);
    } else {
        blackrock::AppConfig app_cfg;
        app_cfg.stream_name = ui_->input_name->text().toStdString();
        app_cfg.stream_type = "ECEPhys";

        // Map combo box index to device type string
        static const char* device_types[] = {
            "hub1", "hub2", "hub3", "nsp", "legacy_nsp", "nplay", "custom"
        };
        int idx = ui_->combo_device_type->currentIndex();
        if (idx >= 0 && idx < 7) {
            app_cfg.device_type = device_types[idx];
        }

        app_cfg.custom_address = ui_->input_address->text().toStdString();
        app_cfg.custom_port = static_cast<uint16_t>(ui_->input_port->value());
        app_cfg.ccf_file = ui_->input_ccf->text().toStdString();

        // Sample group: combo index 0=auto(0), 1-6=group 1-6, 7=none(-1)
        int group_idx = ui_->combo_group->currentIndex();
        app_cfg.sample_group = (group_idx == 7) ? -1 : group_idx;

        // Data format: index 0=Raw(int16), index 1=Scaled(float32)
        app_cfg.scaled = (ui_->combo_format->currentIndex() == 1);
        app_cfg.heartbeat = ui_->check_heartbeat->isChecked();

        auto device_config = blackrock::appConfigToDeviceConfig(app_cfg);
        auto device = std::make_unique<blackrock::CerebusDevice>(device_config);

        auto callback = [this](const std::string& message, bool is_error) {
            QMetaObject::invokeMethod(this, [this, message, is_error]() {
                updateStatus(QString::fromStdString(message), is_error);
            });
        };

        stream_ = std::make_unique<blackrock::StreamThread>(std::move(device), callback);

        if (stream_->start()) {
            setStreaming(true);
        } else {
            stream_.reset();
            QMessageBox::warning(this, "Error", "Failed to start streaming");
        }
    }
}

void MainWindow::onDeviceTypeChanged(int index) {
    bool is_custom = (index == 6); // "Custom" is last item
    ui_->label_address->setVisible(is_custom);
    ui_->input_address->setVisible(is_custom);
    ui_->label_port->setVisible(is_custom);
    ui_->input_port->setVisible(is_custom);

    // Update stream name placeholder to reflect auto-generated name
    static const cbdev::DeviceType device_type_map[] = {
        cbdev::DeviceType::HUB1, cbdev::DeviceType::HUB2, cbdev::DeviceType::HUB3,
        cbdev::DeviceType::NSP, cbdev::DeviceType::LEGACY_NSP,
        cbdev::DeviceType::NPLAY, cbdev::DeviceType::CUSTOM
    };
    if (index >= 0 && index < 7) {
        auto display = blackrock::deviceTypeDisplayName(device_type_map[index]);
        ui_->input_name->setPlaceholderText(
            QString("(auto: Blackrock-%1)").arg(QString::fromStdString(display)));
    }
}

void MainWindow::onBrowseCCF() {
    QString filename = QFileDialog::getOpenFileName(
        this, "Select CCF File", QString(),
        "CCF Files (*.ccf);;All Files (*)"
    );
    if (!filename.isEmpty()) {
        ui_->input_ccf->setText(filename);
    }
}

void MainWindow::onLoadConfig() {
    QString filename = QFileDialog::getOpenFileName(
        this, "Load Configuration", last_config_path_,
        "Configuration Files (*.cfg);;All Files (*)"
    );
    if (!filename.isEmpty()) {
        loadConfig(filename);
    }
}

void MainWindow::onSaveConfig() {
    QString filename = QFileDialog::getSaveFileName(
        this, "Save Configuration", last_config_path_,
        "Configuration Files (*.cfg);;All Files (*)"
    );
    if (!filename.isEmpty()) {
        saveConfig(filename);
    }
}

void MainWindow::onAbout() {
    QString info = QString(
        "<h3>BlackrockOutlet</h3>"
        "<p>Version 0.1.0</p>"
        "<p>Blackrock Cerebus/Neuroport LSL streaming application.</p>"
        "<hr>"
        "<p><b>LSL Library:</b> %1</p>"
        "<p><b>Protocol:</b> %2</p>"
    ).arg(QString::number(lsl::library_version()),
          QString::fromStdString(lsl::library_info()));

    QMessageBox::about(this, "About BlackrockOutlet", info);
}

void MainWindow::loadConfig(const QString& filename) {
    auto config = blackrock::ConfigManager::load(filename.toStdString());
    if (!config) {
        QMessageBox::warning(this, "Load Failed",
            QString("Failed to load configuration from:\n%1").arg(filename));
        return;
    }

    ui_->input_name->setText(QString::fromStdString(config->stream_name));

    // Find device type index
    static const char* device_types[] = {
        "hub1", "hub2", "hub3", "nsp", "legacy_nsp", "nplay", "custom"
    };
    for (int i = 0; i < 7; ++i) {
        if (config->device_type == device_types[i]) {
            ui_->combo_device_type->setCurrentIndex(i);
            break;
        }
    }

    ui_->input_address->setText(QString::fromStdString(config->custom_address));
    ui_->input_port->setValue(config->custom_port);
    ui_->input_ccf->setText(QString::fromStdString(config->ccf_file));

    // Sample group: 0=auto(index 0), 1-6=group(index 1-6), -1=none(index 7)
    if (config->sample_group == -1) {
        ui_->combo_group->setCurrentIndex(7);
    } else if (config->sample_group >= 0 && config->sample_group <= 6) {
        ui_->combo_group->setCurrentIndex(config->sample_group);
    }

    // Data format: index 0=Raw, index 1=Scaled
    ui_->combo_format->setCurrentIndex(config->scaled ? 1 : 0);

    ui_->check_heartbeat->setChecked(config->heartbeat);

    last_config_path_ = filename;
    updateStatus("Loaded: " + filename, false);
}

void MainWindow::saveConfig(const QString& filename) {
    blackrock::AppConfig config;
    config.stream_name = ui_->input_name->text().toStdString();
    config.stream_type = "ECEPhys";

    static const char* device_types[] = {
        "hub1", "hub2", "hub3", "nsp", "legacy_nsp", "nplay", "custom"
    };
    int idx = ui_->combo_device_type->currentIndex();
    if (idx >= 0 && idx < 7) config.device_type = device_types[idx];

    config.custom_address = ui_->input_address->text().toStdString();
    config.custom_port = static_cast<uint16_t>(ui_->input_port->value());
    config.ccf_file = ui_->input_ccf->text().toStdString();

    int group_idx = ui_->combo_group->currentIndex();
    config.sample_group = (group_idx == 7) ? -1 : group_idx;
    config.scaled = (ui_->combo_format->currentIndex() == 1);
    config.heartbeat = ui_->check_heartbeat->isChecked();

    if (blackrock::ConfigManager::save(config, filename.toStdString())) {
        last_config_path_ = filename;
        updateStatus("Saved: " + filename, false);
    } else {
        QMessageBox::warning(this, "Save Failed",
            QString("Failed to save configuration to:\n%1").arg(filename));
    }
}

QString MainWindow::findDefaultConfigFile() {
    QFileInfo exe_info(QCoreApplication::applicationFilePath());
    QString default_name = "BlackrockOutlet.cfg";

    QStringList search_paths = {
        QDir::currentPath(),
        exe_info.absolutePath()
    };
    search_paths.append(QStandardPaths::standardLocations(QStandardPaths::ConfigLocation));

    for (const auto& path : search_paths) {
        QString full_path = path + QDir::separator() + default_name;
        if (QFileInfo::exists(full_path)) return full_path;
    }
    return QString();
}

void MainWindow::updateStatus(const QString& message, bool is_error) {
    ui_->statusbar->showMessage(message, is_error ? 0 : 5000);
    ui_->statusbar->setStyleSheet(is_error ? "color: red;" : "");
}

void MainWindow::setStreaming(bool streaming) {
    ui_->linkButton->setText(streaming ? "Unlink" : "Link");

    ui_->input_name->setEnabled(!streaming);
    ui_->combo_device_type->setEnabled(!streaming);
    ui_->input_address->setEnabled(!streaming);
    ui_->input_port->setEnabled(!streaming);
    ui_->input_ccf->setEnabled(!streaming);
    ui_->btn_browse_ccf->setEnabled(!streaming);
    ui_->combo_group->setEnabled(!streaming);
    ui_->combo_format->setEnabled(!streaming);
    ui_->check_heartbeat->setEnabled(!streaming);
}
