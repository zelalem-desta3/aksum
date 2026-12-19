Name:           aksum
Version:        3.0.1
Release:        1%{?dist}
Summary:        Native Ge'ez and multi-target AKSUM programming language toolchain
License:        MIT
URL:            https://github.com/zelalem-desta3/aksum
Source0:        aksum-%{version}-linux-x86_64.tar.gz
BuildArch:      x86_64
Recommends:     binutils, google-noto-sans-ethiopic-fonts
Suggests:       gcc, clang

%description
AKSUM is a standalone compiled systems and application language supporting
native Unicode Ge'ez (.ኣክ) source files, native x86-64 ELF64 executables,
built-in Linux syscall runtime, WebAssembly (wasm32-wasi / wasm32), LSP server,
DWARF/DAP debugger, profiler, and Ed25519 package manager.

%prep
%setup -q -n AKSUM

%install
rm -rf %{buildroot}
install -d -m 0755 \
    %{buildroot}%{_bindir} \
    %{buildroot}%{_libdir}/aksum/std \
    %{buildroot}%{_libdir}/aksum/runtime \
    %{buildroot}%{_libdir}/aksum/templates \
    %{buildroot}%{_libdir}/aksum/examples \
    %{buildroot}%{_libdir}/aksum/config \
    %{buildroot}%{_libdir}/aksum/fonts \
    %{buildroot}%{_datadir}/mime/packages \
    %{buildroot}%{_docdir}/%{name}/api

install -m 0755 bin/aksum %{buildroot}%{_bindir}/aksum
if [ -f lib/libaksum_rt.a ]; then
    install -m 0644 lib/libaksum_rt.a %{buildroot}%{_libdir}/aksum/libaksum_rt.a
fi
install -m 0644 std/*.ak %{buildroot}%{_libdir}/aksum/std/
cp -a runtime/. %{buildroot}%{_libdir}/aksum/runtime/
cp -a templates/. %{buildroot}%{_libdir}/aksum/templates/
cp -a examples/. %{buildroot}%{_libdir}/aksum/examples/
cp -a config/. %{buildroot}%{_libdir}/aksum/config/
cp -a fonts/. %{buildroot}%{_libdir}/aksum/fonts/
if [ -f config/aksum.xml ]; then
    install -m 0644 config/aksum.xml %{buildroot}%{_datadir}/mime/packages/aksum.xml
fi
install -m 0644 LICENSE VERSION RELEASE_NOTES.md %{buildroot}%{_docdir}/%{name}/ 2>/dev/null || true
cp -a docs/*.md %{buildroot}%{_docdir}/%{name}/ 2>/dev/null || true
cp -a docs/api/. %{buildroot}%{_docdir}/%{name}/api/

%post
if command -v update-mime-database >/dev/null 2>&1; then
    update-mime-database %{_datadir}/mime >/dev/null 2>&1 || true
fi

%postun
if command -v update-mime-database >/dev/null 2>&1; then
    update-mime-database %{_datadir}/mime >/dev/null 2>&1 || true
fi

%files
%license LICENSE
%{_bindir}/aksum
%{_libdir}/aksum/
%{_datadir}/mime/packages/aksum.xml
%{_docdir}/%{name}/

%changelog
* Fri Dec 18 2026 AKSUM Release Team <maintainers@aksum-lang.org> - 3.0.1-1
- Universal distribution layout, aksum doctor/setup/update/uninstall, Debian/RPM/Windows/macOS packaging
