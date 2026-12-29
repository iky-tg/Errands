> [!NOTE]
> **This is a modified (unofficial) version of [Errands](https://github.com/mrvladus/Errands) by Vlad Krupinskii.**
> It is not the original software and is not supported by its author. Please report problems with this fork here, not on the original project.

<div align="center">
  <img src="data/icons/io.github.mrvladus.List.svg" width="150" height="150">

<h1>Errands</h1>

<p>Manage your tasks<p>

<a href="https://circle.gnome.org/">
  <img src="https://circle.gnome.org/assets/button/badge.svg" align="center">
</a>

<p align="center">
    <img src="data/screenshots/main.png" width="500" align="center">
    <img src="data/screenshots/properties.png" width="500" align="center">
</p>

</div>

## What this fork adds

Current version: **fork 1.5.2**, based on Errands **51.3.1**.

- **Planning**: a weekly / monthly calendar of your scheduled tasks (new item in the sidebar). Tasks with a start and a due date show as bars across the days (a task with only one date shows on that day), in their list or task color. Choose one list or all lists. Click a task to open its properties, drag it to move it, or drag its edges to change only its start or due date. While you drag, an arrow shows on each side: hold the task on it to go to the previous or next month (or week). The chosen list and view are remembered. A **Planning button** in the task list splits the page: planning at the top, tasks at the bottom (press it again to hide the planning). This planning opens on the list shown below and follows it when you choose another one in the sidebar; you can still pick another list in it. The planning page has a **task list button** that does the same from there: the tasks below follow the list you choose. Long task titles go on several lines. In the split view, drag a task without dates from the list onto a day to plan it there (start and due date = that day). Right click a task in the planning for a menu: properties, show the main task name before the name of a sub-task (shown as "main task : sub-task", only in the planning, chosen for each sub-task), unschedule (removes its dates and repetition, the task stays in its list), mark as completed, cancel, delete.
- **Right click menu** on a task in the list: properties, mark as completed, cancel, delete.
- **Active tasks**: mark the tasks you are currently working on. They are highlighted, shown at the top of the list, and can be filtered with an "active only" filter.
- **Paused tasks**: mark a task as paused (a task is either active or paused). Paused tasks are highlighted, can be filtered with a "paused only" filter, and go right after the active tasks or at the bottom of the list (setting). A "Show All" item clears both filters.
- **Manual order**: move tasks up and down with arrow buttons or by drag and drop. Moving a task keeps the sort you chose (priority, dates...): your manual order decides between tasks that are equal for that sort.
- **Smarter sorting**: the list sorts itself again as soon as you change a task's priority or dates (even while its properties are still open), and tasks without priority or date always go last. Sorting by start or due date in descending order puts the latest dates first (reversed in the original app).
- **Expand / collapse all** sub-tasks, and the expanded / collapsed state is remembered when you switch lists or restart the app.
- **Better completed / cancelled filters**: hide all of them, or only the main tasks (sub-tasks of an unfinished task stay visible).
- **Sub-task colors**: option to apply a task's color to all its sub-tasks (remembered for each task: they then follow its color), and new sub-tasks inherit the color.
- **System tray icon**, with an option to start Errands in the tray at login.
- **Rename and copy buttons**: rename a task directly, or copy its title to the clipboard.
- **Complete French translation**.
- **Remembers more after a restart**: active / paused tasks, manual order, and the maximized window.
- A crash fix and a fix for the Flatpak development build.

## Install this fork

This fork is not on Flathub. It installs as a separate app (`io.github.mrvladus.List.Devel`), next to the official Errands, which you can keep.

### Option 1: install the ready-made file (easiest)

1. Download `Errands-fork.flatpak` from the [latest release](https://github.com/iky-tg/Errands/releases/latest).
2. Install it by double-clicking it, or with:

```sh
flatpak install --user Errands-fork.flatpak
```

The GNOME runtime it needs is downloaded automatically from Flathub.

### Option 2: build it yourself

You need `git`, `flatpak` and `flatpak-builder`, and the GNOME 51 SDK:

```sh
flatpak install flathub org.gnome.Sdk//51 org.gnome.Platform//51
```

Then:

```sh
git clone -b mes-modifs https://github.com/iky-tg/Errands.git
cd Errands
flatpak-builder --user --install --force-clean _flatpak-build tools/flatpak/io.github.mrvladus.List.Devel.json
flatpak run io.github.mrvladus.List.Devel
```

## About this fork

I am not an experienced developer: these changes were written with the help of Claude (an AI assistant), then tested in daily use for several days.
All credit for Errands itself goes to its author, Vlad Krupinskii. The original license (zlib) applies.

---

## Original Errands

**Features:**

- Add, remove, edit tasks, sub-tasks, and task lists
- Add accent color, time, tags, attachments and notes for each task
- Recurrent tasks
- Drag and Drop support
- Import / Export .ics files
- Sync tasks with Nextcloud or other CalDAV providers

## Install

Install official flatpak from Flathub:

<a href='https://flathub.org/apps/io.github.mrvladus.List'>
    <img width='240' alt='Get it on Flathub' src='https://flathub.org/api/badge?locale=en'/>
</a>

## Build

Use [Gnome Builder](https://flathub.org/en/apps/org.gnome.Builder) for building Flatpak.

## Contribute

#### Translations

You can help translate **Errands** to your language via [Damned Lies](https://l10n.gnome.org/module/Errands/).

#### Pull Requests

Pull requests are welcome!

## Develop

Use [Gnome Builder](https://flathub.org/en/apps/org.gnome.Builder) for development or setup distrobox container:

```sh
make distrobox-setup
```

Build and run:

```sh
make DEVEL=TRUE run
```

Cleanup:

```sh
make clean
```

Look into [Makefile](./Makefile) for more options.
