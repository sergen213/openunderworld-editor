// ou-editor-launcher: the editor's launcher and project browser (docs/launcher.md, docs/projects.md). Qt Widgets, as the
// engine's ou-launcher. Pages: Projects (recent projects, New Project wizard, open / browse / locate / remove), Game
// (game directory, validated with the engine's importer), Editor (renderer, window, default layout, theme) and Version
// (versions, links, update check against the GitHub releases API). Launch starts ou-editor (next to this binary) as a
// child process with the editor's config; its log tail shows when it fails.
// Files: Preferences::gameConfigPath() (ou::config: game dir, renderer, window; ou-editor reads it, the game's
// config.json is only read, to seed it), Preferences::configDir()/launcher.json (layout, theme, last location) and
// editor.json's recent projects (shared with ou-editor's File > Recent Projects).
#include "config/Config.hpp"
#include "edit/Project.hpp"
#include "editor/Preferences.hpp"
#include "game/Progress.hpp"
#include "importer/Importer.hpp"
#include "locale/Locale.hpp"

#include <vulkan/vulkan.h>

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCommandLineParser>
#include <QDateTime>
#include <QElapsedTimer>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <dlfcn.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace {

namespace fs = std::filesystem;
using nlohmann::json;
using ou::editor::Preferences;

QString q(const std::string& s) { return QString::fromStdString(s); }
QString q(const fs::path& p) { return QString::fromStdString(p.string()); }
QString q(const char* t) { return QString::fromUtf8(t); }
std::string s(const QString& t) { return t.toStdString(); }

constexpr const char* kRepo = "https://github.com/sergen213/openunderworld-editor";
constexpr const char* kLatestApi = "https://api.github.com/repos/sergen213/openunderworld-editor/releases/latest";

// ---- settings ------------------------------------------------------------------------------------------------------

fs::path launcherJson() { return Preferences::configDir() / "launcher.json"; }
fs::path logsDir() { return ou::config::stateHome() / "openunderworld-editor" / "logs"; }

// The launcher's choices: the editor's game settings (ou::config, read by ou-editor --config) and its own launcher.json.
struct Settings {
    ou::config::Config cfg;       // as edited
    ou::config::Config onDisk;    // the editor config as last read / written (saveChanges' base)
    bool exists = false;          // the editor config file exists (else the first save writes it whole)
    std::string seededFrom;       // the game's config.json it was seeded from ("" none)
    std::string layout, theme;    // "" = keep the editor's own
    std::string projectsLocation; // the New Project wizard's last location

    // The editor config, else seeded from the game launcher's config.json (read only), else defaults.
    static Settings load() {
        Settings st;
        const fs::path ours = Preferences::gameConfigPath(), game = ou::config::defaultConfigPath();
        std::error_code ec;
        st.exists = fs::exists(ours, ec);
        if (st.exists) st.cfg = ou::config::load(ours); // throws on a malformed file: the caller reports it
        else if (fs::exists(game, ec)) {
            try {
                st.cfg = ou::config::load(game), st.seededFrom = game.string();
            } catch (const std::exception&) {} // the game's problem; the editor starts from defaults
        }
        st.onDisk = st.cfg;
        std::ifstream in(launcherJson());
        if (in) {
            const json j = json::parse(in, nullptr, false);
            if (j.is_object()) {
                st.layout = j.value("layout", ""), st.theme = j.value("theme", ""), st.projectsLocation = j.value("projectsLocation", "");
            }
        }
        return st;
    }

    void save() {
        const fs::path ours = Preferences::gameConfigPath();
        fs::create_directories(ours.parent_path());
        if (exists) cfg = ou::config::saveChanges(ours, onDisk, cfg); // keeps keys ou-editor's Play menus wrote since
        else ou::config::save(ours, cfg), exists = true;
        onDisk = cfg;
        ou::edit::writeAtomic(launcherJson(),
                              json{{"layout", layout}, {"theme", theme}, {"projectsLocation", projectsLocation}}.dump(2) + "\n");
    }
};

// ---- game directory ------------------------------------------------------------------------------------------------

// The importer's scan in words: what was found, and the problems that stop the game from loading.
QString summarize(const json& m, bool& ok) {
    QStringList out, problems;
    const json& ex = m.value("exe", json::object());
    if (ex.contains("error")) problems << "tru.exe: " + q(ex["error"].get<std::string>());
    else {
        out << "tru.exe build: " + q(ex.value("build", "unknown"));
        if (ex.value("build", "unknown") == "unknown") problems << "tru.exe is not a known build (unsupported edition?)";
    }
    const json& archives = m.value("archives", json::array());
    for (const auto& a : archives) {
        const QString name = q(a.value("name", "?"));
        if (a.contains("error")) { problems << name + ": " + q(a["error"].get<std::string>()); continue; }
        out << QString("%1: %2 records in %3 parts").arg(name).arg(a.value("record_count", 0)).arg(a.value("parts", json::array()).size());
        if (!a.value("missing_parts", json::array()).empty()) problems << name + ": missing parts " + q(a["missing_parts"].dump());
        if (a.value("record_errors", 0) > 0) problems << name + ": record errors";
    }
    if (archives.empty()) problems << "no bigfile.000 / patch.000";
    ok = problems.empty();
    out.prepend(ok ? "Game directory OK." : "Problems:\n  - " + problems.join("\n  - "));
    return out.join('\n');
}

struct Level {
    std::string unit;
    QString label;
};

// The start levels the wizard offers: the engine's chapter units (named from the game's English text), then every
// other unit of the game's unitlist.txt. Empty when the game directory cannot be read.
std::vector<Level> levelChoices(const fs::path& gameDir) {
    std::vector<Level> out;
    if (gameDir.empty()) return out;
    std::optional<ou::locale::Strings> names;
    try {
        names = ou::locale::loadStrings(gameDir, ou::locale::Language::English);
    } catch (const std::exception&) {}
    for (size_t i = 0; i < ou::game::kChapters.size(); ++i) {
        const auto& c = ou::game::kChapters[i];
        QString title = i == 0 ? "Prologue" : i + 1 == ou::game::kChapters.size() ? "Epilogue" : QString("Chapter %1").arg(i);
        if (names && names->valid(c.nameId)) title += " — " + q(std::string(names->get(c.nameId)));
        out.push_back({std::string(c.unit), title + " (" + q(std::string(c.unit)) + ")"});
    }
    std::vector<std::string> units;
    try {
        const auto x = ou::importer::extract(gameDir, "\\tr8\\pc-w\\unitlist.txt", std::nullopt, false);
        std::string text(x.bytes.begin(), x.bytes.end()), line;
        std::istringstream in(text);
        std::getline(in, line); // the count
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::string u = line.substr(line.rfind('\\') + 1);
            std::ranges::transform(u, u.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
            if (!u.empty() && std::ranges::none_of(out, [&](const Level& l) { return l.unit == u; })) units.push_back(u);
        }
    } catch (const std::exception&) {
        if (!fs::exists(gameDir / "bigfile.000")) return {}; // not a game directory: no chapters either
    }
    std::ranges::sort(units);
    units.erase(std::unique(units.begin(), units.end()), units.end());
    for (auto& u : units) out.push_back({u, q(u)});
    return out;
}

// ---- renderer probe ------------------------------------------------------------------------------------------------

// What the engine's Vulkan renderer needs (VkRenderer.cpp): a 1.3 loader and a 1.3 GPU with swapchains. "" = present.
std::string vulkanProblem() {
    void* lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return "no Vulkan loader (libvulkan.so.1) is installed";
    std::string why;
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
    auto version = gipa ? reinterpret_cast<PFN_vkEnumerateInstanceVersion>(gipa(nullptr, "vkEnumerateInstanceVersion")) : nullptr;
    auto create = gipa ? reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance")) : nullptr;
    uint32_t loader = VK_API_VERSION_1_0;
    VkInstance inst = VK_NULL_HANDLE;
    if (!version || version(&loader) != VK_SUCCESS || loader < VK_API_VERSION_1_3) why = "the Vulkan loader is older than 1.3";
    else {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO, nullptr, "ou-editor-launcher", 1, "OpenUnderworld", 1, VK_API_VERSION_1_3};
        VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, nullptr, 0, &app, 0, nullptr, 0, nullptr};
        if (create(&ci, nullptr, &inst) != VK_SUCCESS) why = "no Vulkan driver could start";
    }
    if (inst) {
        auto destroy = reinterpret_cast<PFN_vkDestroyInstance>(gipa(inst, "vkDestroyInstance"));
        auto devices = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(inst, "vkEnumeratePhysicalDevices"));
        auto props = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(inst, "vkGetPhysicalDeviceProperties"));
        auto exts = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(gipa(inst, "vkEnumerateDeviceExtensionProperties"));
        uint32_t n = 0;
        devices(inst, &n, nullptr);
        std::vector<VkPhysicalDevice> gpus(n);
        devices(inst, &n, gpus.data());
        bool found = false;
        for (VkPhysicalDevice g : gpus) {
            VkPhysicalDeviceProperties p;
            props(g, &p);
            uint32_t m = 0;
            exts(g, nullptr, &m, nullptr);
            std::vector<VkExtensionProperties> e(m);
            exts(g, nullptr, &m, e.data());
            found = found || (p.apiVersion >= VK_API_VERSION_1_3 &&
                              std::ranges::any_of(e, [](const auto& x) { return std::string_view(x.extensionName) == VK_KHR_SWAPCHAIN_EXTENSION_NAME; }));
        }
        if (!found) why = "no GPU with Vulkan 1.3 and swapchains";
        destroy(inst, nullptr);
    }
    dlclose(lib);
    return why;
}

// ---- projects ------------------------------------------------------------------------------------------------------

struct ProjectEntry {
    fs::path dir;
    bool missing = false;
    std::string name, startLevel, problem; // problem: project.json unreadable (shown, not opened)
    int64_t opened = 0;
    fs::path thumbnail; // newest image in screenshots/ ("" none)
};

std::vector<ProjectEntry> listProjects(const Preferences& prefs) {
    std::vector<ProjectEntry> out;
    for (const auto& d : prefs.recent(Preferences::kRecentProjects)) {
        ProjectEntry e{d};
        e.opened = prefs.projectOpened(d);
        std::error_code ec;
        e.missing = !fs::exists(e.dir / "project.json", ec);
        if (!e.missing) {
            try {
                const auto info = ou::edit::Project::info(e.dir);
                e.name = info.name, e.startLevel = info.settings.value("startLevel", "");
            } catch (const std::exception& x) {
                e.problem = x.what();
            }
            fs::file_time_type newest{};
            for (const auto& f : fs::directory_iterator(e.dir / "screenshots", ec)) {
                const auto ext = f.path().extension();
                if ((ext == ".ppm" || ext == ".png") && f.last_write_time(ec) > newest) newest = f.last_write_time(ec), e.thumbnail = f.path();
            }
        }
        if (e.name.empty()) e.name = e.dir.filename().string();
        out.push_back(std::move(e));
    }
    return out;
}

// Makes the project with the editor's own code (edit::Project): `startLevel` in its settings, `templateDir` copied.
// Returns the error ("" = made).
std::string createProject(const fs::path& dir, const std::string& name, const fs::path& gameDir, const std::string& startLevel,
                          const fs::path& templateDir) {
    if (name.empty()) return "Name the project.";
    if (const auto why = ou::edit::newProjectProblem(dir, gameDir); !why.empty()) return why;
    try {
        auto p = ou::edit::Project::create(dir, name, gameDir, templateDir);
        if (!startLevel.empty()) p.settings()["startLevel"] = startLevel;
        p.save();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

// "0.1.0" < "0.2.0"; a leading "v" ignored. <0, 0, >0.
int compareVersions(QString a, QString b) {
    auto parts = [](QString v) {
        if (v.startsWith('v')) v.remove(0, 1);
        std::vector<int> r;
        for (const auto& p : v.split('.')) r.push_back(p.toInt());
        return r;
    };
    const auto x = parts(a), y = parts(b);
    for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
        const int u = i < x.size() ? x[i] : 0, w = i < y.size() ? y[i] : 0;
        if (u != w) return u < w ? -1 : 1;
    }
    return 0;
}

QString tail(const fs::path& file, int lines) {
    std::ifstream in(file);
    QStringList l;
    for (std::string line; std::getline(in, line);) l << q(line);
    return l.mid(std::max<qsizetype>(0, l.size() - lines)).join('\n');
}

// ---- New Project wizard --------------------------------------------------------------------------------------------

class NewProjectDialog : public QDialog {
public:
    NewProjectDialog(QWidget* parent, const fs::path& gameDir, const QString& location, const std::vector<ProjectEntry>& projects)
        : QDialog(parent), gameDir_(gameDir) {
        setWindowTitle("New Project");
        name_ = new QLineEdit("MyProject");
        name_->setObjectName("name");
        location_ = new QLineEdit(location);
        location_->setObjectName("location");
        auto* browse = new QPushButton("Browse…");
        connect(browse, &QPushButton::clicked, this, [this] {
            const QString d = QFileDialog::getExistingDirectory(this, "Project location", location_->text());
            if (!d.isEmpty()) location_->setText(d);
        });
        auto* locRow = new QHBoxLayout;
        locRow->addWidget(location_, 1);
        locRow->addWidget(browse);
        level_ = new QComboBox;
        level_->setObjectName("level");
        for (const auto& l : levelChoices(gameDir)) level_->addItem(l.label, q(l.unit));
        if (!level_->count()) {
            level_->addItem("(no levels: set a valid game directory on the Game page)");
            level_->setEnabled(false);
            level_->setToolTip("The level list comes from the game's data; the Game page's directory cannot be read.");
        }
        template_ = new QComboBox;
        template_->setObjectName("template");
        template_->addItem("Blank", QString());
        for (const auto& p : projects)
            if (!p.missing && p.problem.empty()) template_->addItem("Copy of " + q(p.name) + " (" + q(p.dir) + ")", q(p.dir));
        auto* otherTemplate = new QPushButton("Other project…");
        otherTemplate->setToolTip("Copy another project directory's levels, assets and settings");
        connect(otherTemplate, &QPushButton::clicked, this, [this] {
            const QString d = QFileDialog::getExistingDirectory(this, "Project to copy");
            if (d.isEmpty()) return;
            template_->addItem("Copy of " + d, d);
            template_->setCurrentIndex(template_->count() - 1);
        });
        auto* tplRow = new QHBoxLayout;
        tplRow->addWidget(template_, 1);
        tplRow->addWidget(otherTemplate);
        target_ = new QLabel;
        target_->setWordWrap(true);
        problem_ = new QLabel;
        problem_->setObjectName("problem");
        problem_->setWordWrap(true);
        problem_->setStyleSheet("color: #d08020");
        buttons_ = new QDialogButtonBox(QDialogButtonBox::Cancel);
        create_ = buttons_->addButton("Create && Open", QDialogButtonBox::AcceptRole);
        connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(create_, &QPushButton::clicked, this, [this] {
            if (error_ = create(); error_.isEmpty()) accept();
            else problem_->setText(error_);
        });
        auto* form = new QFormLayout;
        form->addRow("Name", name_);
        form->addRow("Location", locRow);
        form->addRow("", target_);
        form->addRow("Start level", level_);
        form->addRow("Template", tplRow);
        auto* lay = new QVBoxLayout(this);
        lay->addWidget(new QLabel("A project is a directory of level override documents; the game data is never written."));
        lay->addLayout(form);
        lay->addWidget(problem_);
        lay->addWidget(buttons_);
        connect(name_, &QLineEdit::textChanged, this, [this] { check(); });
        connect(location_, &QLineEdit::textChanged, this, [this] { check(); });
        check();
        resize(640, 0);
    }

    fs::path dir() const { return fs::path(s(location_->text().trimmed())) / s(name_->text().trimmed()); }
    QString location() const { return location_->text().trimmed(); }
    // Why Create is refused ("" = it is not).
    QString problem() const {
        const QString n = name_->text().trimmed();
        if (n.isEmpty()) return "Name the project.";
        if (n.contains('/') || n == "." || n == "..") return "The name is the project's folder name: no '/', '.' or '..'.";
        if (location().isEmpty()) return "Choose where the project folder goes.";
        return q(ou::edit::newProjectProblem(dir(), gameDir_));
    }
    QString create() {
        if (const QString p = problem(); !p.isEmpty()) return p;
        return q(createProject(dir(), s(name_->text().trimmed()), gameDir_, s(level_->currentData().toString()),
                               s(template_->currentData().toString())));
    }
    QLineEdit *name_, *location_;
    QComboBox *level_, *template_;

private:
    void check() {
        target_->setText("Folder: " + q(dir()));
        const QString p = problem();
        problem_->setText(p);
        create_->setEnabled(p.isEmpty());
        create_->setToolTip(p);
    }
    fs::path gameDir_;
    QLabel *target_, *problem_;
    QDialogButtonBox* buttons_;
    QPushButton* create_;
    QString error_;
};

// ---- the launcher --------------------------------------------------------------------------------------------------

class Launcher : public QWidget {
public:
    Launcher() {
        setWindowTitle("OpenUnderworld Editor Launcher");
        setWindowIcon(QIcon::fromTheme("ou-editor"));
        try {
            st_ = Settings::load();
        } catch (const std::exception& e) {
            note_ = "Editor config ignored (" + q(e.what()) + "); saving replaces it.";
            st_.exists = false;
        }
        if (st_.projectsLocation.empty())
            st_.projectsLocation = s(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + "/OpenUnderworld Projects");
        tabs_ = new QTabWidget;
        tabs_->addTab(projectsPage(), "Projects");
        tabs_->addTab(gamePage(), "Game");
        tabs_->addTab(editorPage(), "Editor");
        tabs_->addTab(versionPage(), "Version");
        status_ = new QLabel(note_.isEmpty() ? "Editor config: " + q(Preferences::gameConfigPath()) : note_);
        status_->setObjectName("status");
        status_->setWordWrap(true);
        auto* lay = new QVBoxLayout(this);
        lay->addWidget(tabs_, 1);
        lay->addWidget(status_);
        resize(980, 640);
        refreshProjects();
        if (!st_.cfg.gameDir.empty()) validate();
    }

    // ou-editor's command line for `project` ("" none): the binary next to this one, the editor config, the choices.
    std::pair<QString, QStringList> editorCommand(const fs::path& project) const {
        QStringList args{"--config", q(Preferences::gameConfigPath())};
        if (!project.empty()) args << "--project" << q(project);
        if (!st_.layout.empty()) args << "--layout" << q(st_.layout);
        if (!st_.theme.empty()) args << "--theme" << q(st_.theme);
        return {QCoreApplication::applicationDirPath() + "/ou-editor", args};
    }

    // Saves the settings and starts ou-editor; "" = started.
    QString launch(const fs::path& project) {
        if (st_.cfg.gameDir.empty()) {
            tabs_->setCurrentIndex(1);
            return say("Set the game directory first (Game page).");
        }
        if (QString why = save(); !why.isEmpty()) return why;
        const auto [program, args] = editorCommand(project);
        if (!QFileInfo(program).isExecutable()) return say("ou-editor is missing next to the launcher: " + program);
        fs::create_directories(logsDir());
        const fs::path log = logsDir() / s("editor-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz") + ".log");
        std::ofstream(log) << "ou-editor-launcher: " << s(program + " " + args.join(' ')) << '\n';
        auto* p = new QProcess(this);
        p->setProgram(program);
        p->setArguments(args);
        p->setStandardOutputFile(q(log), QIODevice::Append);
        p->setStandardErrorFile(q(log), QIODevice::Append);
        connect(p, &QProcess::finished, this, [this, p, log](int code, QProcess::ExitStatus how) {
            p->deleteLater();
            --running_;
            refreshProjects(); // the editor may have opened / made others
            if (code != 0 || how != QProcess::NormalExit) {
                const QString what = how == QProcess::CrashExit ? "crashed" : QString("exited with code %1").arg(code);
                say("ou-editor " + what + "; log " + q(log));
                if (isVisible()) {
                    QMessageBox box(QMessageBox::Warning, "ou-editor " + what, "ou-editor " + what + ". The end of its log (" + q(log) + "):",
                                    QMessageBox::Ok, this);
                    box.setDetailedText(tail(log, 60));
                    box.exec();
                }
            } else say("ou-editor closed.");
            if (!running_ && !isVisible()) QApplication::quit(); // the window was closed while it ran
        });
        p->start();
        if (!p->waitForStarted(5000)) {
            p->deleteLater();
            return say("Could not start " + program + ": " + p->errorString());
        }
        ++running_;
        if (!project.empty()) {
            prefs_.load(), prefs_.touchProject(project.string()), prefs_.save();
            refreshProjects();
        }
        say(QString("Started ou-editor (pid %1); log %2").arg(p->processId()).arg(q(log)));
        return "";
    }

    // Writes the editor config and launcher.json; "" = saved.
    QString save() {
        try {
            st_.save();
        } catch (const std::exception& e) {
            return say("Not saved: " + q(e.what()));
        }
        return "";
    }

    void refreshProjects() {
        prefs_.load();
        projects_ = listProjects(prefs_);
        list_->clear();
        for (const auto& p : projects_) {
            const QString opened = p.opened ? QDateTime::fromSecsSinceEpoch(p.opened).toString("yyyy-MM-dd hh:mm") : "—";
            auto* it = new QTreeWidgetItem(QStringList{q(p.name), q(p.dir), opened, p.missing ? "(missing)" : q(p.startLevel.empty() ? std::string(ou::game::kChapters[0].unit) : p.startLevel)});
            it->setData(0, Qt::UserRole, q(p.dir));
            if (!p.thumbnail.empty()) {
                const QString key = q(p.thumbnail);
                if (!thumbs_.contains(key)) thumbs_.insert(key, QIcon(QPixmap::fromImage(QImage(key).scaled(128, 72, Qt::KeepAspectRatio, Qt::SmoothTransformation))));
                it->setIcon(0, thumbs_.value(key));
            }
            if (p.missing || !p.problem.empty()) {
                for (int c = 0; c < 4; ++c) it->setForeground(c, palette().color(QPalette::Disabled, QPalette::Text));
                it->setToolTip(0, p.missing ? "No project.json at this path: Locate… it or Remove from List." : q(p.problem));
            }
            list_->addTopLevelItem(it);
        }
        filter();
        selectionChanged();
    }

    const ProjectEntry* selected() const {
        const auto items = list_->selectedItems();
        if (items.empty()) return nullptr;
        const fs::path d = s(items[0]->data(0, Qt::UserRole).toString());
        const auto it = std::ranges::find_if(projects_, [&](const ProjectEntry& p) { return p.dir == d; });
        return it == projects_.end() ? nullptr : &*it;
    }
    void select(const fs::path& dir) {
        for (int i = 0; i < list_->topLevelItemCount(); ++i)
            if (list_->topLevelItem(i)->data(0, Qt::UserRole).toString() == q(dir)) list_->setCurrentItem(list_->topLevelItem(i));
    }

    // Adds an existing project directory to the list (Browse / Locate); "" = added.
    QString addProject(const fs::path& dir, const fs::path& replaces = {}) {
        if (const auto why = ou::edit::openProjectProblem(dir); !why.empty()) return say(q(dir) + ": " + q(why));
        try {
            (void)ou::edit::Project::info(dir);
        } catch (const std::exception& e) {
            return say(q(e.what()));
        }
        prefs_.load();
        if (!replaces.empty()) prefs_.forgetProject(replaces.string());
        prefs_.touchProject(fs::absolute(dir).lexically_normal().string());
        prefs_.save();
        refreshProjects();
        select(fs::absolute(dir).lexically_normal());
        return "";
    }
    void removeProject(const fs::path& dir) { // from the list only: the directory stays
        prefs_.load(), prefs_.forgetProject(dir.string()), prefs_.save();
        refreshProjects();
        say("Removed " + q(dir) + " from the list (its files are untouched).");
    }

    // Opens the wizard; on Create the project is made and opened.
    void newProject() {
        if (st_.cfg.gameDir.empty()) {
            tabs_->setCurrentIndex(1);
            say("Set the game directory first (Game page): a project belongs to a game install and may not live inside it.");
            return;
        }
        NewProjectDialog d(this, st_.cfg.gameDir, q(st_.projectsLocation), projects_);
        if (d.exec() != QDialog::Accepted) return;
        st_.projectsLocation = s(d.location());
        prefs_.load(), prefs_.touchProject(d.dir().string()), prefs_.save();
        refreshProjects();
        select(d.dir());
        launch(d.dir());
    }

    void validate() {
        const fs::path dir = s(gameDir_->text().trimmed());
        if (dir.empty()) { gameOut_->setPlainText("Choose the game directory."); return; }
        validateBtn_->setEnabled(false);
        gameOut_->setPlainText("Checking " + q(dir) + " …");
        auto* w = new QFutureWatcher<std::pair<json, std::string>>(this);
        connect(w, &QFutureWatcherBase::finished, this, [this, w] {
            const auto [m, err] = w->result();
            w->deleteLater();
            validateBtn_->setEnabled(true);
            bool ok = false;
            gameOut_->setPlainText(err.empty() ? summarize(m, ok) : "Cannot read it: " + q(err));
            gameOk_ = ok;
            if (onValidated) onValidated();
        });
        ou::importer::ScanOptions opt;
        opt.hashFiles = false; // the build and the archives; hashing reads the whole install
        w->setFuture(QtConcurrent::run([dir, opt]() -> std::pair<json, std::string> {
            try { return {ou::importer::scan(dir, opt), {}}; } catch (const std::exception& e) { return {json(), e.what()}; }
        }));
    }

    QTabWidget* tabs_;
    QLabel* status_;
    QTreeWidget* list_;
    QLineEdit *filter_, *gameDir_;
    QPushButton *open_, *show_, *locate_, *remove_, *validateBtn_, *useGame_, *check_;
    QPlainTextEdit* gameOut_;
    QComboBox *renderer_, *layout_, *theme_;
    QSpinBox *width_, *height_;
    QCheckBox *fullscreen_, *vsync_;
    QLabel* update_;
    Settings st_;
    Preferences prefs_;
    std::vector<ProjectEntry> projects_;
    bool gameOk_ = false;
    std::function<void()> onValidated; // self-test
    int running_ = 0;

protected:
    void closeEvent(QCloseEvent* e) override {
        if (running_) { // keep the AppImage mounted and the children reaped: quit once the editors close
            hide();
            e->ignore();
            return;
        }
        e->accept();
        QApplication::quit();
    }
    void changeEvent(QEvent* e) override {
        if (e->type() == QEvent::ActivationChange && isActiveWindow()) refreshProjects(); // ou-editor may have changed the list
        QWidget::changeEvent(e);
    }

private:
    QString note_;
    QHash<QString, QIcon> thumbs_;

    QString say(const QString& text) {
        status_->setText(text);
        return text;
    }

    void filter() {
        const QString f = filter_->text().trimmed();
        for (int i = 0; i < list_->topLevelItemCount(); ++i) {
            auto* it = list_->topLevelItem(i);
            it->setHidden(!f.isEmpty() && !it->text(0).contains(f, Qt::CaseInsensitive) && !it->text(1).contains(f, Qt::CaseInsensitive));
        }
    }

    void selectionChanged() {
        const ProjectEntry* p = selected();
        const bool usable = p && !p->missing && p->problem.empty();
        open_->setEnabled(usable);
        open_->setToolTip(!p ? "Select a project." : p->missing ? "The project is missing: Locate… it." : !p->problem.empty() ? q(p->problem) : "");
        show_->setEnabled(p && !p->missing);
        show_->setToolTip(p && p->missing ? "The project is missing." : "");
        remove_->setEnabled(p != nullptr);
        locate_->setEnabled(p && p->missing);
        locate_->setToolTip(p && !p->missing ? "Only for a missing project." : "Point the list at the project's new place.");
    }

    QWidget* projectsPage() {
        auto* w = new QWidget;
        filter_ = new QLineEdit;
        filter_->setObjectName("filter");
        filter_->setPlaceholderText("Filter by name or path");
        connect(filter_, &QLineEdit::textChanged, this, [this] { filter(); });
        list_ = new QTreeWidget;
        list_->setObjectName("projects");
        list_->setHeaderLabels({"Project", "Path", "Last opened", "Start level"});
        list_->setRootIsDecorated(false);
        list_->setIconSize({128, 72});
        list_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
        connect(list_, &QTreeWidget::itemSelectionChanged, this, [this] { selectionChanged(); });
        connect(list_, &QTreeWidget::itemDoubleClicked, this, [this] {
            if (const auto* p = selected(); p && !p->missing && p->problem.empty()) launch(p->dir);
        });
        auto* create = new QPushButton("New Project…");
        connect(create, &QPushButton::clicked, this, [this] { newProject(); });
        open_ = new QPushButton("Open");
        open_->setDefault(true);
        connect(open_, &QPushButton::clicked, this, [this] { if (const auto* p = selected()) launch(p->dir); });
        auto* browse = new QPushButton("Browse…");
        auto* menu = new QMenu(browse);
        menu->addAction("project.json…", this, [this] {
            const QString f = QFileDialog::getOpenFileName(this, "Open project", QString(), "Editor project (project.json)");
            if (!f.isEmpty() && addProject(fs::path(s(f)).parent_path()).isEmpty()) launch(fs::path(s(f)).parent_path());
        });
        menu->addAction("Project folder…", this, [this] {
            const QString d = QFileDialog::getExistingDirectory(this, "Open project folder");
            if (!d.isEmpty() && addProject(s(d)).isEmpty()) launch(s(d));
        });
        browse->setMenu(menu);
        remove_ = new QPushButton("Remove from List");
        connect(remove_, &QPushButton::clicked, this, [this] { if (const auto* p = selected()) removeProject(p->dir); });
        show_ = new QPushButton("Show in File Manager");
        connect(show_, &QPushButton::clicked, this, [this] { if (const auto* p = selected()) QDesktopServices::openUrl(QUrl::fromLocalFile(q(p->dir))); });
        locate_ = new QPushButton("Locate…");
        connect(locate_, &QPushButton::clicked, this, [this] {
            const auto* p = selected();
            if (!p) return;
            const fs::path old = p->dir;
            const QString d = QFileDialog::getExistingDirectory(this, "Where is " + q(p->name) + "?");
            if (!d.isEmpty()) addProject(s(d), old);
        });
        auto* noProject = new QPushButton("Editor Without Project");
        noProject->setToolTip("Start ou-editor on chapter 0's unit with no project open");
        connect(noProject, &QPushButton::clicked, this, [this] { launch({}); });
        auto* buttons = new QVBoxLayout;
        for (QPushButton* b : {create, open_, browse, show_, locate_, remove_}) buttons->addWidget(b);
        buttons->addStretch();
        buttons->addWidget(noProject);
        auto* row = new QHBoxLayout;
        auto* left = new QVBoxLayout;
        left->addWidget(filter_);
        left->addWidget(list_, 1);
        row->addLayout(left, 1);
        row->addLayout(buttons);
        auto* lay = new QVBoxLayout(w);
        lay->addLayout(row);
        return w;
    }

    QWidget* gamePage() {
        auto* w = new QWidget;
        gameDir_ = new QLineEdit(q(st_.cfg.gameDir));
        gameDir_->setObjectName("gameDir");
        gameDir_->setPlaceholderText("Tomb Raider: Underworld install directory (holds tru.exe, bigfile.000)");
        connect(gameDir_, &QLineEdit::editingFinished, this, [this] { setGameDir(s(gameDir_->text().trimmed())); });
        auto* browse = new QPushButton("Browse…");
        connect(browse, &QPushButton::clicked, this, [this] {
            const QString d = QFileDialog::getExistingDirectory(this, "Game directory", gameDir_->text());
            if (!d.isEmpty()) gameDir_->setText(d), setGameDir(s(d));
        });
        validateBtn_ = new QPushButton("Validate");
        connect(validateBtn_, &QPushButton::clicked, this, [this] { validate(); });
        auto* row = new QHBoxLayout;
        row->addWidget(gameDir_, 1);
        row->addWidget(browse);
        row->addWidget(validateBtn_);
        // The game launcher's directory (its config.json, read only).
        std::string theirs;
        try {
            theirs = ou::config::load(ou::config::defaultConfigPath()).gameDir;
        } catch (const std::exception&) {}
        auto* shared = new QLabel(theirs.empty() ? "The game's launcher (ou-launcher) has no game directory set."
                                                 : "The game's launcher uses: " + q(theirs));
        shared->setWordWrap(true);
        useGame_ = new QPushButton("Use It");
        useGame_->setEnabled(!theirs.empty());
        useGame_->setToolTip(theirs.empty() ? "Nothing to take: " + q(ou::config::defaultConfigPath()) + " sets no game directory."
                                            : "Use the game launcher's directory (its config.json is only read).");
        connect(useGame_, &QPushButton::clicked, this, [this, theirs] { gameDir_->setText(q(theirs)), setGameDir(theirs); });
        auto* sharedRow = new QHBoxLayout;
        sharedRow->addWidget(shared, 1);
        sharedRow->addWidget(useGame_);
        gameOut_ = new QPlainTextEdit;
        gameOut_->setObjectName("gameOut");
        gameOut_->setReadOnly(true);
        auto* lay = new QVBoxLayout(w);
        lay->addWidget(new QLabel("<b>Game directory</b> — your own copy of Tomb Raider: Underworld. Read only: nothing in it is "
                                  "written, and projects may not live inside it."));
        lay->addLayout(row);
        lay->addLayout(sharedRow);
        lay->addWidget(gameOut_, 1);
        return w;
    }

    void setGameDir(const std::string& dir) {
        if (dir == st_.cfg.gameDir) return;
        st_.cfg.gameDir = dir;
        if (save().isEmpty()) say("Game directory saved to " + q(Preferences::gameConfigPath()));
        validate();
    }

    QWidget* editorPage() {
        auto* w = new QWidget;
        const auto& c = st_.cfg;
        renderer_ = new QComboBox;
        renderer_->setObjectName("renderer");
        renderer_->addItem("Auto (Vulkan, else OpenGL)", "auto");
        renderer_->addItem("Vulkan", "vulkan");
        renderer_->addItem("OpenGL 4.6", "opengl");
        if (const auto why = vulkanProblem(); !why.empty()) { // as the engine would find it
            auto* m = qobject_cast<QStandardItemModel*>(renderer_->model());
            m->item(1)->setEnabled(false);
            m->item(1)->setToolTip("Unavailable: " + q(why));
            renderer_->setItemText(0, "Auto (OpenGL here: " + q(why) + ")");
        }
        renderer_->setCurrentIndex(std::max(0, renderer_->findData(q(c.renderer))));
        width_ = new QSpinBox, height_ = new QSpinBox;
        width_->setRange(640, 7680), height_->setRange(480, 4320);
        width_->setValue(c.width), height_->setValue(c.height);
        fullscreen_ = new QCheckBox("Fullscreen");
        fullscreen_->setChecked(c.fullscreen);
        vsync_ = new QCheckBox("VSync");
        vsync_->setChecked(c.vsync);
        layout_ = new QComboBox;
        layout_->setObjectName("layout");
        theme_ = new QComboBox;
        theme_->setObjectName("theme");
        layout_->addItem("Keep the editor's last layout", QString());
        theme_->addItem("Keep the editor's current theme", QString());
        // The editor's own lists (its presets and themes; the launcher keeps no copy of them).
        for (auto [box, flag] : {std::pair{layout_, "--list-layouts"}, std::pair{theme_, "--list-themes"}}) {
            QProcess p;
            p.start(QCoreApplication::applicationDirPath() + "/ou-editor", {flag});
            if (!p.waitForFinished(10000) || p.exitCode() != 0) {
                box->setEnabled(false);
                box->setToolTip("ou-editor next to the launcher did not list them");
                continue;
            }
            for (const QString& l : QString::fromUtf8(p.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts))
                if (const auto f = l.split('\t'); f.size() == 2) box->addItem(f[1], f[0]);
        }
        layout_->setCurrentIndex(std::max(0, layout_->findData(q(st_.layout))));
        theme_->setCurrentIndex(std::max(0, theme_->findData(q(st_.theme))));
        auto collect = [this] {
            st_.cfg.renderer = s(renderer_->currentData().toString());
            st_.cfg.width = width_->value(), st_.cfg.height = height_->value();
            st_.cfg.fullscreen = fullscreen_->isChecked(), st_.cfg.vsync = vsync_->isChecked();
            st_.layout = s(layout_->currentData().toString()), st_.theme = s(theme_->currentData().toString());
            if (save().isEmpty()) say("Saved; applied the next time the editor starts.");
        };
        for (QComboBox* b : {renderer_, layout_, theme_}) connect(b, &QComboBox::activated, this, collect);
        for (QSpinBox* b : {width_, height_}) connect(b, &QSpinBox::editingFinished, this, collect);
        for (QCheckBox* b : {fullscreen_, vsync_}) connect(b, &QCheckBox::toggled, this, collect);
        auto* size = new QHBoxLayout;
        size->addWidget(width_);
        size->addWidget(new QLabel("×"));
        size->addWidget(height_);
        size->addWidget(fullscreen_);
        size->addWidget(vsync_);
        size->addStretch();
        auto* form = new QFormLayout(w);
        form->addRow("Renderer", renderer_);
        form->addRow("Window", size);
        form->addRow("Default layout", layout_);
        form->addRow("Theme", theme_);
        form->addRow("", new QLabel("Saved to " + q(Preferences::gameConfigPath()) + " and " + q(launcherJson()) +
                                    "; ou-editor reads them when it starts."));
        return w;
    }

    QWidget* versionPage() {
        auto* w = new QWidget;
        auto* info = new QLabel(QString("<b>OpenUnderworld Editor %1</b> (engine OpenUnderworld %2, Qt %3)<br><a href=\"%4\">%4</a> · "
                                        "<a href=\"%4/releases\">Releases</a>")
                                    .arg(OU_EDITOR_VERSION, OU_ENGINE_VERSION, qVersion(), kRepo));
        info->setOpenExternalLinks(true);
        info->setTextInteractionFlags(Qt::TextBrowserInteraction);
        check_ = new QPushButton("Check for Updates");
        update_ = new QLabel;
        update_->setObjectName("update");
        update_->setOpenExternalLinks(true);
        update_->setWordWrap(true);
        if (qEnvironmentVariableIsSet("OU_DISABLE_UPDATES")) {
            check_->setEnabled(false);
            check_->setToolTip("OU_DISABLE_UPDATES is set");
        }
        connect(check_, &QPushButton::clicked, this, [this] {
            check_->setEnabled(false);
            update_->setText("Asking GitHub for the latest release…");
            auto* net = new QNetworkAccessManager(this);
            QNetworkRequest req{QUrl(kLatestApi)};
            req.setHeader(QNetworkRequest::UserAgentHeader, "ou-editor-launcher/" OU_EDITOR_VERSION); // GitHub's API wants one
            req.setRawHeader("Accept", "application/vnd.github+json");
            QNetworkReply* r = net->get(req);
            connect(r, &QNetworkReply::finished, this, [this, r, net] {
                check_->setEnabled(true);
                const QString tag = QJsonDocument::fromJson(r->readAll()).object().value("tag_name").toString();
                if (r->error() != QNetworkReply::NoError || tag.isEmpty())
                    update_->setText("Could not check: " + (r->error() != QNetworkReply::NoError ? r->errorString() : "no release tag in the reply"));
                else if (compareVersions(OU_EDITOR_VERSION, tag) < 0)
                    update_->setText(QString("Version %1 is available: <a href=\"%2/releases/latest\">download it</a>.").arg(tag, kRepo));
                else update_->setText("Up to date (latest release " + tag + ").");
                r->deleteLater(), net->deleteLater();
            });
        });
        auto* lay = new QVBoxLayout(w);
        lay->addWidget(info);
        auto* row = new QHBoxLayout;
        row->addWidget(check_);
        row->addWidget(update_, 1);
        lay->addLayout(row);
        lay->addStretch();
        return w;
    }
};

// ---- self-test (ctest editor_launcher_self_test, offscreen) --------------------------------------------------------

int selfTest() {
    int failed = 0;
    auto check = [&](bool ok, const std::string& what) {
        std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
        failed += !ok;
    };
    // Every path under absolute scratch XDG dirs, or nothing runs (the user's config must never be touched).
    for (const char* v : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME"})
        if (const char* x = std::getenv(v); !x || *x != '/') {
            std::printf("FAIL %s must be an absolute scratch directory\n", v);
            return 1;
        }
    const fs::path scratch = fs::path(std::getenv("XDG_DATA_HOME")) / "launcher-test";
    fs::remove_all(scratch);
    const fs::path game = scratch / "game", projects = scratch / "projects";
    fs::create_directories(game), fs::create_directories(projects);

    // The game launcher's config seeds the editor's and is never written.
    ou::config::Config theirs;
    theirs.gameDir = game.string(), theirs.width = 1600, theirs.renderer = "opengl";
    ou::config::save(ou::config::defaultConfigPath(), theirs);
    const auto gameBytes = [] { std::ifstream in(ou::config::defaultConfigPath()); return std::string(std::istreambuf_iterator<char>(in), {}); };
    const std::string before = gameBytes();
    {
        Settings st = Settings::load();
        check(!st.exists && st.cfg.gameDir == game.string() && st.cfg.width == 1600 && st.cfg.renderer == "opengl", "editor config seeded from the game's");
        st.cfg.renderer = "vulkan", st.cfg.height = 900, st.cfg.fullscreen = true, st.layout = "lighting", st.theme = "slate";
        st.save();
        const Settings back = Settings::load();
        check(back.exists && back.cfg.renderer == "vulkan" && back.cfg.height == 900 && back.cfg.fullscreen && back.cfg.width == 1600 &&
                  back.layout == "lighting" && back.theme == "slate",
              "config round trip");
        check(gameBytes() == before, "the game's config.json untouched");
        const auto read = ou::config::load(Preferences::gameConfigPath());
        check(read.renderer == "vulkan" && read.gameDir == game.string(), "ou-editor reads the saved settings (ou::config)");
    }

    // Projects: create (validation refusals first), list, remove.
    check(!createProject(game / "inside", "x", game, "", {}).empty(), "refused: a project inside the game directory");
    check(!createProject("relative/dir", "x", game, "", {}).empty(), "refused: a relative path");
    check(!createProject(projects / "a", "", game, "", {}).empty(), "refused: no name");
    check(!createProject(projects / "a", "A", {}, "", {}).empty(), "refused: no game directory");
    check(createProject(projects / "a", "A", game, "l4_trailstart", {}).empty(), "project A created");
    check(!createProject(projects / "a", "A", game, "", {}).empty(), "refused: the directory holds a project");
    fs::create_directories(projects / "a" / "variants");
    std::ofstream(projects / "a" / "variants" / "v.ou-level.json") << "{}";
    check(createProject(projects / "b", "B", game, "", projects / "a").empty(), "project B created from A");
    check(!createProject(projects / "a" / "sub", "C", game, "", projects / "a").empty(), "refused: inside its template");
    const auto infoA = ou::edit::Project::info(projects / "a"), infoB = ou::edit::Project::info(projects / "b");
    check(infoA.name == "A" && infoA.settings.value("startLevel", "") == "l4_trailstart", "A's name and start level in project.json");
    check(infoB.name == "B" && infoB.settings.value("startLevel", "") == "l4_trailstart" && fs::exists(projects / "b" / "variants" / "v.ou-level.json"),
          "B copied A's settings and files");
    {
        Launcher w;
        w.show();
        QApplication::processEvents();
        check(w.addProject(projects / "a").isEmpty() && w.addProject(projects / "b").isEmpty(), "A and B added to the list");
        check(!w.addProject(projects / "none").isEmpty(), "refused: a directory without project.json");
        w.prefs_.load();
        w.prefs_.touchProject((projects / "gone").string()); // a project that moved away
        w.prefs_.save();
        w.refreshProjects();
        check(w.list_->topLevelItemCount() == 3, "three listed");
        const auto byDir = [&](const fs::path& d) {
            return std::ranges::find_if(w.projects_, [&](const auto& p) { return p.dir == d; });
        };
        check(byDir(projects / "gone")->missing && !byDir(projects / "a")->missing && byDir(projects / "a")->name == "A" &&
                  byDir(projects / "a")->opened > 0,
              "missing project flagged; A listed with name and time");
        w.select(projects / "gone");
        check(!w.open_->isEnabled() && w.locate_->isEnabled(), "a missing project: Open disabled, Locate enabled");
        check(w.addProject(projects / "a", projects / "gone").isEmpty() && byDir(projects / "gone") == w.projects_.end(), "Locate replaces it");
        w.filter_->setText(q(projects / "b")); // a path (names match too; "B" alone is in the build directory's path)
        int shown = 0;
        for (int i = 0; i < w.list_->topLevelItemCount(); ++i) shown += !w.list_->topLevelItem(i)->isHidden();
        check(shown == 1, "the filter shows B only");
        w.filter_->clear();
        w.removeProject(projects / "b");
        check(byDir(projects / "b") == w.projects_.end() && fs::exists(projects / "b" / "project.json"), "B removed from the list, its files kept");

        const auto [program, args] = w.editorCommand(projects / "a");
        check(program == QCoreApplication::applicationDirPath() + "/ou-editor", "launches the ou-editor next to the launcher");
        check(args == QStringList{"--config", q(Preferences::gameConfigPath()), "--project", q(projects / "a"), "--layout", "lighting", "--theme", "slate"},
              "command line: " + s(args.join(' ')));

        // A real start: the ou-editor next to the launcher, on the fake game directory, fails before any window (no
        // bigfile.000); the launcher notices the exit and its log holds the command line and the reason.
        w.hide(); // no message box
        check(w.launch(projects / "a").isEmpty() && w.running_ == 1, "ou-editor started as a child process");
        QElapsedTimer t;
        t.start();
        while (w.running_ && t.elapsed() < 60000) QApplication::processEvents(QEventLoop::WaitForMoreEvents, 100);
        check(!w.running_ && w.status_->text().contains("exited with code"), "its failure reported: " + s(w.status_->text()));
        fs::path log;
        for (const auto& e : fs::directory_iterator(logsDir())) log = e.path();
        const QString text = tail(log, 100);
        check(text.startsWith("ou-editor-launcher: " + program + " --config") && text.contains("bigfile.000"), "its log: command line and reason");

        // The wizard's refusals through its widgets.
        NewProjectDialog d(&w, game, q(projects), w.projects_);
        d.name_->setText("C");
        d.location_->setText(q(game));
        check(d.problem().contains("inside the game directory"), "wizard refuses a location in the game directory");
        d.location_->setText(q(projects));
        d.name_->setText("a");
        check(d.problem().contains("already holds a project"), "wizard refuses an existing project");
        d.name_->setText("c/d");
        check(!d.problem().isEmpty(), "wizard refuses a name with '/'");
        d.name_->setText("C");
        check(d.problem().isEmpty() && d.create().isEmpty() && fs::exists(projects / "C" / "project.json"), "wizard creates C");
    }
    check(compareVersions("0.1.0", "v0.2.0") < 0 && compareVersions("v1.0", "1.0.0") == 0 && compareVersions("0.10.0", "0.9.9") > 0, "version compare");

    // With the real game (read only): the importer accepts it and the wizard lists its levels.
    if (const char* real = std::getenv("OU_GAME_DIR"); real && *real) {
        const auto levels = levelChoices(real);
        check(levels.size() > ou::game::kChapters.size() && levels[4].unit == "l4_trailstart" &&
                  std::ranges::any_of(levels, [](const Level& l) { return l.unit == "l4_ballcourt"; }),
              "level list: chapters, then the unit list (" + std::to_string(levels.size()) + ")");
        bool ok = false;
        summarize(ou::importer::scan(real, {.hashFiles = false}), ok);
        check(ok, "the game directory validates");
    } else std::printf("SKIP real game checks (no OU_GAME_DIR)\n");
    check(levelChoices(game).empty(), "no levels from a directory that is not a game");
    std::printf("%s\n", failed ? "editor launcher self-test FAILED" : "editor launcher self-test passed");
    return failed ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("ou-editor-launcher");
    QApplication::setApplicationVersion(OU_EDITOR_VERSION);
    QApplication::setDesktopFileName("ou-editor");
    QCommandLineParser cli;
    cli.setApplicationDescription("OpenUnderworld Editor launcher: projects, game directory, editor settings");
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption tab("tab", "Open on page index (0 Projects, 1 Game, 2 Editor, 3 Version).", "n", "0");
    QCommandLineOption grab("grab", "Save a PNG of the window and exit.", "file");
    QCommandLineOption self("self-test", "Run the launcher's checks offscreen in scratch XDG directories and exit (ctest).");
    cli.addOptions({tab, grab, self});
    cli.process(app);
    if (cli.isSet(self)) return selfTest();
    QApplication::setQuitOnLastWindowClosed(false); // closeEvent quits, or hides while an editor still runs
    Launcher w;
    w.tabs_->setCurrentIndex(cli.value(tab).toInt());
    w.show();
    if (cli.isSet(grab)) QTimer::singleShot(800, &w, [&w, f = cli.value(grab)] { w.grab().save(f); QApplication::quit(); });
    return app.exec();
}
