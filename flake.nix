# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

{
  description = "Fractalust: Koronis Rift, Rescue on Fractalus! and The Eidolon (C64) for Linux, Windows, WebAssembly and R36S";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      forLinux = nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ];

      # VERSION is the only place where the version is written. "-dev" gains
      # .<revCount>+g<rev>, with revCount 0 in a shallow clone.
      versionBase = nixpkgs.lib.fileContents ./VERSION;
      version =
        if nixpkgs.lib.hasInfix "-dev" versionBase
        then "${versionBase}.${toString (self.revCount or 0)}+g${self.shortRev or self.dirtyShortRev or "dirty"}"
        else versionBase;

      # SteamVR's OpenXR runtime loads these by name and does not know the Nix
      # store, see preload_libraries() in src/vr.cpp
      openxrLibraryPath = pkgs: pkgs.lib.makeLibraryPath [
        pkgs.libuuid pkgs.libglvnd pkgs.vulkan-loader
      ];

      # The builds for other systems and the website, nix/*.nix
      buildsFor = system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          source = pkgs.lib.fileset.toSource {
            root = ./.;
            fileset = pkgs.lib.fileset.unions [ ./CMakeLists.txt ./VERSION ./src ./tests ./third_party ./mk ];
          };
        in rec {
          inherit pkgs source;
          win = import ./nix/windows.nix { inherit pkgs version source; };
          wasm = import ./nix/wasm.nix {
            inherit pkgs version source;
            sdlSrc = pkgs.sdl3.src;
            sdlVersion = pkgs.sdl3.version;
          };
          r36s = import ./nix/r36s.nix { inherit pkgs version source; };
          site = import ./nix/site.nix {
            inherit pkgs self version;
            packages = {
              fractalust-win64-zip = win.win64Zip;
              fractalust-r36s-portmaster-zip = r36s.portmasterZip;
              fractalust-wasm = wasm.fractalustWasm;
            };
          };
        };
    in {
      packages = forLinux (system:
        let
          inherit (buildsFor system) pkgs source win wasm r36s site;
          launcher = import ./nix/launcher.nix { inherit pkgs; game = "fractalust"; };
        in {
          default = self.packages.${system}.fractalust;

          # Uses built-in C64 ROM replacements by default (--rom-dir or $FRACTALUST_ROM_DIR override)
          fractalust = pkgs.stdenv.mkDerivation {
            pname = "fractalust";
            inherit version;
            src = source;
            nativeBuildInputs = [ pkgs.cmake pkgs.ninja ];
            buildInputs = [ pkgs.sdl3 pkgs.openxr-loader pkgs.openvr pkgs.libglvnd ];
            cmakeFlags = [ "-DPROJECT_VERSION_FULL=${version}" ];
            doCheck = true;
            postInstall = launcher.install;
            postFixup = ''
              patchelf --add-rpath ${openxrLibraryPath pkgs} $out/bin/fractalust
            '';
            meta = {
              mainProgram = "fractalust";
              license = pkgs.lib.licenses.gpl3Plus;
            };
          };

          # Uses the C64 ROMs from the VICE package
          with-vice-roms = pkgs.writeShellApplication {
            name = "fractalust";
            text = ''
              export FRACTALUST_ROM_DIR="''${FRACTALUST_ROM_DIR:-${pkgs.vice}/share/vice/C64}"
              exec ${pkgs.lib.getExe self.packages.${system}.fractalust} "$@"
            '';
          };

          fractalust-win64 = win.win64;
          fractalust-win64-zip = win.win64Zip;
          sdl3-wasm = wasm.sdl3Wasm;
          fractalust-wasm = wasm.fractalustWasm;
          arkos-sysroot = r36s.sysroot;
          sdl3-r36s = r36s.sdl3;
          fractalust-r36s = r36s.r36s;
          fractalust-r36s-portmaster = r36s.portmaster;
          fractalust-r36s-portmaster-zip = r36s.portmasterZip;
        } // site.packages);

      # `nix flake check` only evaluates packages, but it builds checks
      checks = forLinux (system:
        let pkgs = nixpkgs.legacyPackages.${system};
        in self.packages.${system} // import ./nix/checks.nix {
          inherit pkgs self version;
          programs = { fractalust = self.packages.${system}.fractalust; };
        });

      apps = forLinux (system:
        let
          inherit (buildsFor system) win wasm site;
        in {
          fractalust-win64 = win.win64App;
          fractalust-wasm = wasm.serveApp;
        } // site.apps);

      devShells = forLinux (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          dev = import ./nix/dev-commands.nix {
            inherit pkgs;
            game = "fractalust";
            libraries = [ pkgs.libuuid pkgs.libglvnd pkgs.vulkan-loader ];
          };
        in {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.fractalust ];
            packages = dev.packages;
            inherit (dev) shellHook;
          };
        });
    };
}
