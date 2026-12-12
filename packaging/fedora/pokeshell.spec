Name:           pokeshell
Version:        0.1.0
Release:        1%{?dist}
Summary:        Lightweight native Hyprland desktop shell
License:        MIT
Source0:        %{name}-%{version}.tar.gz
BuildRequires:  cmake gcc-c++ ninja-build pkgconf-pkg-config
BuildRequires:  wayland-devel wayland-protocols-devel libxkbcommon-devel
BuildRequires:  pango-devel cairo-devel fontconfig-devel systemd-devel librsvg2-devel
BuildRequires:  pulseaudio-libs-devel pam-devel tomlplusplus-devel stb_image-devel

%description
Bar, launcher, notification daemon, control center, OSD, lock screen and
wallpaper/theme switcher for Hyprland. Single native binary, no web runtime.

%prep
%autosetup

%build
%cmake -G Ninja -DCMAKE_BUILD_TYPE=Release
%cmake_build

%check
%ctest

%install
%cmake_install

%files
%{_bindir}/pokeshell
%{_datadir}/pokeshell/
%config(noreplace) %{_sysconfdir}/pam.d/pokeshell
