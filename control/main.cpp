#include "../grant_names.h"

#include <QApplication>
#include <QByteArray>
#include <QCoreApplication>
#include <QCloseEvent>
#include <QFormLayout>
#include <QInputDialog>
#include <QProcess>
#include <QProcessEnvironment>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStatusBar>
#include <QStyle>
#include <QTimer>
#include <QVariant>
#include <QVBoxLayout>
#include <QWidget>

class ControlWindow final : public QMainWindow
{
public:
    ControlWindow()
    {
        setWindowTitle(tr("AI File Exchange"));
        auto *content = new QWidget(this);
        setCentralWidget(content);
        auto *layout = new QVBoxLayout(content);

        auto *testSetup = new QGroupBox(tr("Settings"), content);
        auto *setupLayout = new QVBoxLayout(testSetup);
        layout->addWidget(testSetup);
        auto *folderRow = new QHBoxLayout;
        folder_ = new QLineEdit(this);
        folder_->setReadOnly(true);
        folder_->setPlaceholderText(tr("Select the test working folder"));
        browse_ = new QPushButton(tr("Browse…"), this);
        folderRow->addWidget(folder_);
        folderRow->addWidget(browse_);
        setupLayout->addLayout(folderRow);

        auto *settings = new QFormLayout;
        profile_ = new QLineEdit(this);
        auto *profileRow = new QHBoxLayout;
        createProfile_ = new QPushButton(tr("Create profile"), this);
        profileRow->addWidget(profile_);
        profileRow->addWidget(createProfile_);
        settings->addRow(tr("Tunnel profile"), profileRow);
        setupLayout->addLayout(settings);
        setupStatus_ = new QLabel(testSetup);
        setupStatus_->setWordWrap(true);
        setupStatus_->setTextFormat(Qt::PlainText);
        setupLayout->addWidget(setupStatus_);
        connect(profile_, &QLineEdit::textChanged, this, &ControlWindow::refresh);

        auto *session = new QGroupBox(tr("Session"), content);
        auto *sessionLayout = new QVBoxLayout(session);
        layout->addWidget(session);
        auto *processButtons = new QHBoxLayout;
        setup_ = new QPushButton(tr("Set local password"), this);
        start_ = new QPushButton(tr("Start tunnel"), this);
        stop_ = new QPushButton(tr("Stop tunnel"), this);
        processButtons->addWidget(setup_);
        processButtons->addWidget(start_);
        processButtons->addWidget(stop_);
        processButtons->addStretch();
        sessionLayout->addLayout(processButtons);
        processStatus_ = new QLabel(tr("Tunnel stopped"), this);
        processStatus_->setTextFormat(Qt::PlainText);
        processStatus_->setWordWrap(true);
        sessionLayout->addWidget(processStatus_);
        process_ = new QProcess(this);
        profileProcess_ = new QProcess(this);
        connect(createProfile_, &QPushButton::clicked, this, &ControlWindow::createProfile);
        connect(profileProcess_, &QProcess::finished, this, &ControlWindow::profileFinished);
        connect(profileProcess_, &QProcess::errorOccurred, this, &ControlWindow::profileError);
        connect(setup_, &QPushButton::clicked, this, &ControlWindow::setupPassword);
        connect(start_, &QPushButton::clicked, this, &ControlWindow::startTunnel);
        connect(stop_, &QPushButton::clicked, this, &ControlWindow::stopTunnel);
        connect(process_, &QProcess::started, this, &ControlWindow::sendPassword);
        connect(process_, &QProcess::finished, this, &ControlWindow::tunnelFinished);
        connect(process_, &QProcess::errorOccurred, this, &ControlWindow::processError);

        auto *access = new QGroupBox(tr("Access"), content);
        auto *accessLayout = new QVBoxLayout(access);
        layout->addWidget(access, 1);
        auto *lists = new QHBoxLayout;
        readBox_ = makeGrantList(tr("Files/folders for reading"), read_, false);
        writeBox_ = makeGrantList(tr("Files/folders for writing"), write_, true);
        lists->addWidget(readBox_, 1);
        lists->addWidget(writeBox_, 1);
        accessLayout->addLayout(lists, 1);
        auto *permissions = new QHBoxLayout;
        grant_ = new QPushButton(tr("Enable listed access"), this);
        revoke_ = new QPushButton(tr("Revoke access"), this);
        permissions->addStretch();
        permissions->addWidget(grant_);
        permissions->addWidget(revoke_);
        accessLayout->addLayout(permissions);

        status_ = new QLabel(this);
        status_->setTextFormat(Qt::PlainText);
        status_->setWordWrap(true);
        accessLayout->addWidget(status_);
        resize(860, 530);

        connect(browse_, &QPushButton::clicked, this, &ControlWindow::selectFolder);
        connect(grant_, &QPushButton::clicked, this, &ControlWindow::enableGrants);
        connect(revoke_, &QPushButton::clicked, this, &ControlWindow::revoke);

        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, &ControlWindow::refresh);
        loadSetup();
        timer->start(500);
        refresh();
    }

protected:
    void closeEvent(QCloseEvent *event) override
    {
        if (profileProcess_->state() != QProcess::NotRunning) {
            event->ignore();
            return;
        }
        stopTunnel();
        if (process_->state() != QProcess::NotRunning && !process_->waitForFinished(3000)) {
            event->ignore();
            return;
        }
        if (!error_.isEmpty()) {
            event->ignore();
            return;
        }
        saveSetup();
        event->accept();
    }

private:
    void loadSetup()
    {
        settings_.beginGroup(QStringLiteral("testSetup"));
        const auto folder = settings_.value(QStringLiteral("folder")).toString();
        const auto profile = settings_.value(QStringLiteral("tunnelProfile")).toString();
        tunnelId_ = settings_.value(QStringLiteral("tunnelId")).toString();
        settings_.endGroup();

        folder_->setText(folder);
        profile_->setText(profile);
        if (fixtureReady()) {
            loadEntries(read_, false);
            loadEntries(write_, true);
        }
    }

    void saveSetup()
    {
        settings_.beginGroup(QStringLiteral("testSetup"));
        settings_.setValue(QStringLiteral("folder"), folder_->text());
        settings_.setValue(QStringLiteral("tunnelProfile"), profile_->text().trimmed());
        settings_.setValue(QStringLiteral("tunnelId"), tunnelId_);
        settings_.endGroup();
        settings_.sync();
        if (settings_.status() != QSettings::NoError)
            QMessageBox::warning(this, tr("Settings"), tr("AI File Exchange could not save the test setup."));
    }

    QString tunnelPath() const
    {
        return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("tunnel-client.exe"));
    }

    bool tunnelAvailable() const
    {
        const QFileInfo tunnel(tunnelPath());
        return tunnel.isAbsolute() && tunnel.isFile();
    }

    QStringList setupIssues() const
    {
        QStringList issues;
        if (folder_->text().isEmpty())
            issues.append(tr("Select the test working folder."));
        else if (!fixtureReady())
            issues.append(tr("The test working folder must contain FileExchangeServer.exe, Exchange and Logs."));
        if (profile_->text().trimmed().isEmpty())
            issues.append(tr("Enter the tunnel profile for this working folder."));
        return issues;
    }

    void createProfile()
    {
        if (!fixtureReady() || process_->state() != QProcess::NotRunning
                || profileProcess_->state() != QProcess::NotRunning)
            return;
        const QFileInfo tunnel(tunnelPath());
        if (!tunnel.isAbsolute() || !tunnel.isFile()) {
            processStatus_->setText(tr("Tunnel client unavailable."));
            return;
        }
        static const QRegularExpression profileName(QStringLiteral("\\A[A-Za-z0-9][A-Za-z0-9_-]*\\z"));
        const QString name = profile_->text().trimmed();
        if (!profileName.match(name).hasMatch()) {
            processStatus_->setText(tr("Enter a new profile name using letters, digits, hyphens or underscores. Start with a letter or digit."));
            return;
        }
        bool accepted = false;
        const QString id = QInputDialog::getText(this, tr("Create tunnel profile"),
            tr("Existing tunnel ID for profile %1").arg(name), QLineEdit::Normal, tunnelId_, &accepted).trimmed();
        if (!accepted)
            return;
        static const QRegularExpression tunnelId(QStringLiteral("\\Atunnel_[0-9a-fA-F]{32}\\z"));
        if (!tunnelId.match(id).hasMatch()) {
            processStatus_->setText(tr("Enter a tunnel ID beginning with tunnel_ followed by 32 hexadecimal digits."));
            return;
        }

        tunnelId_ = id;
        const QDir fixture(QDir::fromNativeSeparators(folder_->text()));
        const QString command = QStringLiteral(
            "\"%1\" --tunnel-diagnostic --read-fixture \"%2\" --recover-on-startup --enable-writes")
            .arg(fixture.filePath(QStringLiteral("FileExchangeServer.exe")), fixture.absolutePath());

        auto environment = QProcessEnvironment::systemEnvironment();
        environment.remove("CONTROL_PLANE_API_KEY");
        environment.remove("FILEEXCHANGE_LOCAL_UNLOCK");
        profileProcess_->setProcessEnvironment(environment);
        profileProcess_->setProgram(tunnel.absoluteFilePath());
        profileProcess_->setWorkingDirectory(tunnel.absolutePath());
        // init refuses to replace existing profiles unless --force is supplied.
        profileProcess_->setArguments({QStringLiteral("init"), QStringLiteral("--sample"),
            QStringLiteral("sample_mcp_stdio_local"), QStringLiteral("--profile"), name,
            QStringLiteral("--tunnel-id"), id, QStringLiteral("--mcp-command"), command});
        processStatus_->setText(tr("Creating tunnel profile %1…").arg(name));
        profileProcess_->start(QIODevice::ReadOnly);
        refresh();
    }

    void profileFinished(int code, QProcess::ExitStatus status)
    {
        const QString details = QString::fromLocal8Bit(profileProcess_->readAllStandardError()).trimmed();
        profileProcess_->readAllStandardOutput();
        if (status == QProcess::NormalExit && code == 0)
            processStatus_->setText(tr("Profile %1 created. Start the tunnel when ready.").arg(profile_->text().trimmed()));
        else if (status == QProcess::CrashExit)
            processStatus_->setText(tr("The tunnel client stopped unexpectedly during profile creation."));
        else if (details.isEmpty())
            processStatus_->setText(tr("Profile creation failed with exit code %1.").arg(code));
        else
            processStatus_->setText(tr("Profile creation failed with exit code %1. %2").arg(code).arg(details.left(500)));
        refresh();
    }

    void profileError(QProcess::ProcessError error)
    {
        if (error == QProcess::FailedToStart) {
            processStatus_->setText(tr("Could not start the tunnel client. %1").arg(profileProcess_->errorString()));
            refresh();
        }
    }

    void setupPassword()
    {
        if (!fixtureReady() || ready() || process_->state() != QProcess::NotRunning)
            return;
        bool accepted = false;
        QString password = QInputDialog::getText(this, tr("Set local password"),
            tr("New local password"), QLineEdit::Password, {}, &accepted);
        if (!accepted || password.isEmpty())
            return;
        QString confirmation = QInputDialog::getText(this, tr("Set local password"),
            tr("Confirm password"), QLineEdit::Password, {}, &accepted);
        if (accepted && password == confirmation)
            password_ = password.toUtf8();
        password.fill(QChar(u'\0'));
        confirmation.fill(QChar(u'\0'));
        if (password_.isEmpty()) {
            if (accepted)
                processStatus_->setText(tr("The two password entries must match."));
            return;
        }
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.remove("CONTROL_PLANE_API_KEY");
        environment.remove("FILEEXCHANGE_LOCAL_UNLOCK");
        settingPassword_ = true;
        process_->setProcessEnvironment(environment);
        process_->setWorkingDirectory(folder_->text());
        process_->setProgram(QDir(QCoreApplication::applicationDirPath())
                                .filePath(QStringLiteral("FileExchangeSession.exe")));
        process_->setArguments({QStringLiteral("--setup"), folder_->text()});
        processStatus_->setText(tr("Setting local password…"));
        process_->start();
        refresh();
    }

    void startTunnel()
    {
        if (!ready() || process_->state() != QProcess::NotRunning)
            return;
        const QFileInfo helper(QDir(QCoreApplication::applicationDirPath())
                                   .filePath(QStringLiteral("FileExchangeSession.exe")));
        const QFileInfo tunnel(tunnelPath());
        const QString profile = profile_->text().trimmed();
        if (!helper.isFile() || !tunnel.isAbsolute() || !tunnel.isFile() || profile.isEmpty()) {
            processStatus_->setText(tr("Check the tunnel profile and make sure FileExchangeSession.exe and tunnel-client.exe are beside FileExchangeControl.exe."));
            return;
        }
        revoke();
        if (!error_.isEmpty())
            return;
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.remove("PYTHONHOME");
        environment.remove("PYTHONPATH");
        bool accepted = false;
        if (environment.value("CONTROL_PLANE_API_KEY").isEmpty()) {
            const QString key = QInputDialog::getText(this, tr("Tunnel runtime key"),
                tr("Tunnel runtime API key"), QLineEdit::Password, {}, &accepted);
            if (!accepted || key.isEmpty())
                return;
            environment.insert("CONTROL_PLANE_API_KEY", key);
        }
        QString password = QInputDialog::getText(this, tr("Local unlock"),
            tr("Local password"), QLineEdit::Password, {}, &accepted);
        if (!accepted || password.isEmpty())
            return;
        password_ = password.toUtf8();
        password.fill(QChar(u'\0'));
        stopping_ = false;
        settingPassword_ = false;
        process_->setProcessEnvironment(environment);
        process_->setWorkingDirectory(folder_->text());
        process_->setProgram(helper.absoluteFilePath());
        process_->setArguments({folder_->text(), tunnel.absoluteFilePath(), profile});
        process_->setProcessChannelMode(QProcess::ForwardedChannels);
        processStatus_->setText(tr("Starting local tunnel session. Verify the connection before enabling access."));
        process_->start();
        refresh();
    }

    void sendPassword()
    {
        const qint64 written = process_->write(password_);
        const qsizetype size = password_.size();
        password_.fill('\0');
        password_.clear();
        process_->closeWriteChannel();
        if (written != size)
            stopTunnel();
    }

    void stopTunnel()
    {
        revoke();
        if (process_->state() != QProcess::NotRunning) {
            stopping_ = true;
            processStatus_->setText(tr("Stopping tunnel…"));
            process_->kill();
        }
    }

    void tunnelFinished(int code, QProcess::ExitStatus status)
    {
        revoke();
        if (settingPassword_) {
            settingPassword_ = false;
            stopping_ = false;
            if (status == QProcess::NormalExit && code == 0)
                processStatus_->setText(tr("Local password configured."));
            else if (code == 9)
                processStatus_->setText(tr("A local password is already configured."));
            else
                processStatus_->setText(tr("Password setup did not complete."));
            refresh();
            return;
        }
        const bool stoppedByUser = stopping_;
        stopping_ = false;
        if (stoppedByUser || (status == QProcess::NormalExit && code == 0))
            processStatus_->setText(tr("Tunnel stopped"));
        else if (code == 3)
            processStatus_->setText(tr("Incorrect local password."));
        else if (code == 4)
            processStatus_->setText(tr("Configure the password with Set local password."));
        else if (code == 6)
            processStatus_->setText(tr("Windows could not assign the process tree to a Job Object. The tunnel was not started."));
        else
            processStatus_->setText(tr("The session ended with code %1. Check the selected profile and runtime key.").arg(code));
        refresh();
    }

    void processError(QProcess::ProcessError error)
    {
        if (error != QProcess::FailedToStart)
            return;
        password_.fill('\0');
        password_.clear();
        settingPassword_ = false;
        processStatus_->setText(tr("Could not start the native session helper: %1").arg(process_->errorString()));
        refresh();
    }

    static constexpr auto ReadMarker = "read.grants.json";
    static constexpr auto WriteMarker = "write.grants.json";

    QString marker(const char *name) const
    {
        return QDir(folder_->text()).filePath(QString::fromLatin1(name));
    }

    bool fixtureReady() const
    {
        if (folder_->text().isEmpty() || !QDir::isAbsolutePath(QDir::fromNativeSeparators(folder_->text())))
            return false;
        const QDir folder(folder_->text());
        return QFileInfo(folder.filePath("FileExchangeServer.exe")).isFile()
            && QFileInfo(folder.filePath("Exchange")).isDir()
            && QFileInfo(folder.filePath("Logs")).isDir();
    }

    bool ready() const
    {
        return fixtureReady() && QFileInfo(marker("local_unlock.json")).isFile();
    }

    bool usableMarker(const char *name) const
    {
        const QFileInfo info(marker(name));
        return info.isFile() && !info.isSymLink();
    }

    void selectFolder()
    {
        const QString selected = QFileDialog::getExistingDirectory(
            this, tr("Select test working folder"), folder_->text());
        if (selected.isEmpty())
            return;
        revoke();
        if (!error_.isEmpty())
            return;
        const bool changed = folder_->text().isEmpty() || QDir(selected) != QDir(folder_->text());
        folder_->setText(QDir::toNativeSeparators(selected));
        if (changed)
            profile_->clear();
        loadEntries(read_, false);
        loadEntries(write_, true);
        error_.clear();
        refresh();
    }

    QGroupBox *makeGrantList(const QString &title, QListWidget *&list, bool writing)
    {
        auto *box = new QGroupBox(title, this);
        auto *layout = new QVBoxLayout(box);
        list = new QListWidget(box);
        list->setAccessibleName(title);
        list->setSelectionMode(QAbstractItemView::ExtendedSelection);
        layout->addWidget(list);
        auto *buttons = new QHBoxLayout;
        auto *destination = new QPushButton(tr("Add file path…"), box);
        auto *folder = new QPushButton(tr("Add folder…"), box);
        folder->setToolTip(tr("Share a project folder and its subfolders."));
        auto *remove = new QPushButton(tr("Remove"), box);
        for (auto *button : {destination, folder, remove}) {
            button->setProperty("writing", writing);
            buttons->addWidget(button);
        }
        connect(destination, &QPushButton::clicked, this, &ControlWindow::addFilePath);
        connect(folder, &QPushButton::clicked, this, &ControlWindow::addFolder);
        connect(remove, &QPushButton::clicked, this, &ControlWindow::removeEntries);
        layout->addLayout(buttons);
        return box;
    }

    QString settingsKey(bool writing) const
    {
        const auto path = QDir::cleanPath(QDir::fromNativeSeparators(folder_->text())).toCaseFolded();
        return QStringLiteral("fixtures/") + QString::fromLatin1(path.toUtf8().toHex())
            + (writing ? QStringLiteral("/write") : QStringLiteral("/read"));
    }

    void addEntry(QListWidget *list, const QString &value)
    {
        for (int i = 0; i < list->count(); ++i) {
            if (list->item(i)->data(Qt::UserRole).toString() == value)
                return;
        }
        auto *item = new QListWidgetItem(value == QStringLiteral("*")
                                       ? tr("Exchange folder")
                                       : externalGrant(value) ? QDir::toNativeSeparators(value.mid(1)) : value, list);
        item->setData(Qt::UserRole, value);
        if (value == QStringLiteral("*") || value.startsWith(u'+'))
            item->setIcon(style()->standardIcon(QStyle::SP_DirIcon));
    }

    void loadEntries(QListWidget *list, bool writing)
    {
        list->clear();
        const auto key = settingsKey(writing);
        // Preselect the dedicated Exchange folder for a new list. Do not
        // restore it when the user has explicitly saved an empty list.
        // This changes the display only; access still requires enableGrants().
        if (!settings_.contains(key)) {
            addEntry(list, QStringLiteral("*"));
            return;
        }
        const auto saved = settings_.value(key).toStringList();
        for (const auto &value : saved) {
            if (value == QStringLiteral("*") || validName(value) || (writing ? externalWriteGrant(value) : externalGrant(value)))
                addEntry(list, value);
        }
    }

    QStringList entries(const QListWidget *list) const
    {
        QStringList values;
        for (int i = 0; i < list->count(); ++i)
            values.append(list->item(i)->data(Qt::UserRole).toString());
        return values;
    }

    void saveEntries(bool writing)
    {
        QListWidget *list = writing ? write_ : read_;
        const auto values = entries(list);
        error_.clear();
        if (grantsActive_ && !writeGrant(writing ? WriteMarker : ReadMarker, values)) {
            const QString updateError = error_;
            revoke();
            if (error_.isEmpty())
                error_ = updateError;
        }
        settings_.setValue(settingsKey(writing), values);
        settings_.sync();
        if (settings_.status() != QSettings::NoError && error_.isEmpty())
            error_ = tr("Could not save the access list for this fixture.");
        refresh();
    }

    QString exchangePath() const
    {
        return QDir(folder_->text()).filePath(QStringLiteral("Exchange"));
    }

    void addFilePath()
    {
        const bool writing = sender()->property("writing").toBool();
        QFileDialog dialog(this, tr("Select a file path"), exchangePath());
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.setFileMode(QFileDialog::AnyFile);
        dialog.setOption(QFileDialog::DontConfirmOverwrite);
        dialog.setLabelText(QFileDialog::Accept, tr("Add"));
        if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty())
            return;
        const QFileInfo info(dialog.selectedFiles().constFirst());
        const QString entry = u'@' + QDir::cleanPath(QDir::fromNativeSeparators(info.absoluteFilePath()));
        if (!(writing ? externalWriteGrant(entry) : externalGrant(entry))
                || !info.dir().exists() || info.isSymLink()
                || (info.exists() && !info.isFile())) {
            error_ = tr("Select a file path in an existing local folder using a supported filename.");
            refresh();
            return;
        }
        if (info.dir() == QDir(exchangePath()) && validName(info.fileName()))
            addEntry(writing ? write_ : read_, info.fileName());
        else
            addEntry(writing ? write_ : read_, entry);
        saveEntries(writing);
    }

    void addFolder()
    {
        const bool writing = sender()->property("writing").toBool();
        const auto title = writing ? tr("Select a folder for writing") : tr("Select a folder for reading");
        const auto chosen = QFileDialog::getExistingDirectory(this, title, exchangePath());
        if (chosen.isEmpty())
            return;
        if (QDir(chosen) == QDir(exchangePath())) {
            addEntry(writing ? write_ : read_, QStringLiteral("*"));
        } else {
            const QFileInfo info(chosen);
            const QString entry = u'+' + QDir::cleanPath(QDir::fromNativeSeparators(info.absoluteFilePath()));
            if (!externalGrant(entry) || !info.isDir() || info.isSymLink()) {
                error_ = tr("Select an ordinary folder on a local drive.");
                refresh();
                return;
            }
            addEntry(writing ? write_ : read_, entry);
        }
        saveEntries(writing);
    }

    void removeEntries()
    {
        const bool writing = sender()->property("writing").toBool();
        auto *list = writing ? write_ : read_;
        const auto selected = list->selectedItems();
        for (auto *item : selected)
            delete item;
        if (!selected.isEmpty())
            saveEntries(writing);
    }

    bool writeGrant(const char *name, const QStringList &values)
    {
        const QString path = marker(name);
        const QFileInfo info(path);
        if (info.isSymLink() || (info.exists() && !info.isFile())) {
            error_ = tr("Unexpected access file type at %1").arg(path);
            return false;
        }
        if (values.isEmpty()) {
            QFile file(path);
            if (!info.exists() || file.remove())
                return true;
            error_ = tr("%1: %2").arg(path, file.errorString());
            return false;
        }
        const auto data = QJsonDocument(QJsonArray::fromStringList(values)).toJson(QJsonDocument::Compact);
        QSaveFile file(path);
        if (data.size() <= 1024 * 1024 && file.open(QIODevice::WriteOnly)
                && file.write(data) == data.size() && file.commit())
            return true;
        error_ = tr("Could not update access file %1. %2").arg(path, file.errorString());
        return false;
    }

    void enableGrants()
    {
        if (!ready() || process_->state() != QProcess::Running || settingPassword_ || stopping_)
            return;
        error_.clear();
        if (writeGrant(ReadMarker, entries(read_)) && writeGrant(WriteMarker, entries(write_)))
            grantsActive_ = true;
        else {
            const QString grantError = error_;
            revoke();
            if (error_.isEmpty())
                error_ = grantError;
        }
        refresh();
    }

    void revoke()
    {
        error_.clear();
        grantsActive_ = false;
        if (ready()) {
            writeGrant(WriteMarker, {});
            const QString writeError = error_;
            writeGrant(ReadMarker, {});
            if (error_.isEmpty())
                error_ = writeError;
        }
        refresh();
    }

    void refresh()
    {
        const bool valid = ready();
        const bool reads = valid && usableMarker(ReadMarker);
        const bool writes = valid && usableMarker(WriteMarker);
        const bool sessionActive = process_->state() != QProcess::NotRunning;
        const bool creatingProfile = profileProcess_->state() != QProcess::NotRunning;
        const bool active = sessionActive || creatingProfile;
        if (creatingProfile)
            statusBar()->showMessage(tr("Creating profile"));
        else if (sessionActive)
            statusBar()->showMessage(settingPassword_ ? tr("Setting local password") : tr("Session helper active"));
        else
            statusBar()->showMessage(tr("Session stopped"));
        browse_->setEnabled(!active);
        profile_->setEnabled(!active);
        const auto issues = setupIssues();
        setupStatus_->setText(issues.join(u'\n'));
        setupStatus_->setVisible(!issues.isEmpty());
        createProfile_->setEnabled(fixtureReady() && tunnelAvailable()
                                   && !profile_->text().trimmed().isEmpty() && !active);
        setup_->setEnabled(fixtureReady() && !valid && !active);
        start_->setEnabled(valid && tunnelAvailable() && issues.isEmpty() && !active);
        stop_->setEnabled(sessionActive && !settingPassword_);
        readBox_->setEnabled(fixtureReady() && !stopping_ && !creatingProfile);
        writeBox_->setEnabled(fixtureReady() && !stopping_ && !creatingProfile);
        grant_->setEnabled(valid && process_->state() == QProcess::Running && !settingPassword_
                           && !stopping_ && !grantsActive_ && (read_->count() || write_->count()));
        revoke_->setEnabled(valid && (reads || writes || grantsActive_));
        if (!error_.isEmpty())
            status_->setText(error_);
        else if (!fixtureReady())
            status_->setText(tr("Select a test working folder in Settings."));
        else if (!valid)
            status_->setText(tr("Set a local password for this fixture."));
        else if (!issues.isEmpty())
            status_->setText(tr("Complete the tunnel settings above."));
        else if (reads && writes)
            status_->setText(tr("Listed reads and writes enabled."));
        else if (reads)
            status_->setText(tr("Listed reads enabled."));
        else if (writes)
            status_->setText(tr("Listed writes enabled."));
        else if (grantsActive_)
            status_->setText(tr("No files or folders are listed."));
        else {
            const QFileInfo readMarker(marker(ReadMarker));
            const QFileInfo writeMarker(marker(WriteMarker));
            if (readMarker.exists() || readMarker.isSymLink()
                    || writeMarker.exists() || writeMarker.isSymLink())
                status_->setText(tr("Unexpected local marker type. Check the working folder."));
            else
                status_->setText(tr("Access revoked. Both local authorization markers are absent."));
        }
    }

    QSettings settings_{QStringLiteral("File Exchange"), QStringLiteral("File Exchange")};
    QLabel *setupStatus_;
    QString tunnelId_;
    QLineEdit *folder_;
    QLineEdit *profile_;
    QPushButton *browse_;
    QPushButton *setup_;
    QPushButton *createProfile_;
    QPushButton *start_;
    QPushButton *stop_;
    QLabel *processStatus_;
    QProcess *process_;
    QProcess *profileProcess_;
    QByteArray password_;
    bool stopping_ = false;
    bool settingPassword_ = false;
    QGroupBox *readBox_;
    QGroupBox *writeBox_;
    QListWidget *read_;
    QListWidget *write_;
    QPushButton *grant_;
    bool grantsActive_ = false;
    QPushButton *revoke_;
    QLabel *status_;
    QString error_;
};

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setStyle(QStringLiteral("Fusion"));
    ControlWindow window;
    window.show();
    return app.exec();
}
