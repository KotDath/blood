Name: ru.kotdath.bloodcounter
Version: 0.1
Release: 6
Summary: Blood UI counter for Aurora OS
License: MIT AND FTL
URL: https://github.com/KotDath/blood

%description
Touch counter using the Blood UI scene engine, Wayland and OpenGL ES.

%install
install -Dm755 %{_sourcedir}/%{name} %{buildroot}%{_bindir}/%{name}
install -Dm644 %{_sourcedir}/%{name}.desktop %{buildroot}%{_datadir}/applications/%{name}.desktop
for file in LICENSE FTL.TXT HarfBuzz.txt xkbcommon.txt; do
    install -Dm644 %{_sourcedir}/$file %{buildroot}%{_datadir}/%{name}/$file
done
for size in 86 108 128 172; do
    install -Dm644 %{_sourcedir}/$size.png %{buildroot}%{_datadir}/icons/hicolor/${size}x${size}/apps/%{name}.png
done

%files
%defattr(644,root,root,755)
%attr(755,root,root) %{_bindir}/%{name}
%{_datadir}/%{name}
%{_datadir}/applications/%{name}.desktop
%{_datadir}/icons/hicolor/*/apps/%{name}.png
