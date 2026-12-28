# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

{
  description = "Koronis Rift (C64) for Linux, Windows, WebAssembly and R36S";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      forLinux = nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ];
      version = "0.1.0";

      # SteamVR's OpenXR runtime loads these by name and does not know the Nix
      # store, see preload_libraries() in src/vr.cpp
      openxrLibraryPath = pkgs: pkgs.lib.makeLibraryPath [
        pkgs.libuuid pkgs.libglvnd pkgs.vulkan-loader
      ];
    in {
      packages = forLinux (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          source = pkgs.lib.fileset.toSource {
            root = ./.;
            fileset = pkgs.lib.fileset.unions [ ./CMakeLists.txt ./src ./tests ./third_party ./mk ];
          };
          win = import ./nix/windows.nix { inherit pkgs version source; };
          wasm = import ./nix/wasm.nix {
            inherit pkgs version source;
            sdlSrc = pkgs.sdl3.src;
            sdlVersion = pkgs.sdl3.version;
          };
          r36s = import ./nix/r36s.nix { inherit pkgs version source; };
        in {
          default = self.packages.${system}.koronisrift;

          # Needs --rom-dir or $KORONISRIFT_ROM_DIR
          koronisrift = pkgs.stdenv.mkDerivation {
            pname = "koronisrift";
            inherit version;
            src = source;
            nativeBuildInputs = [ pkgs.cmake pkgs.ninja ];
            buildInputs = [ pkgs.sdl3 pkgs.openxr-loader pkgs.libglvnd ];
            doCheck = true;
            postFixup = ''
              patchelf --add-rpath ${openxrLibraryPath pkgs} $out/bin/koronisrift
            '';
            meta.mainProgram = "koronisrift";
          };

          # Uses the C64 ROMs from the VICE package
          with-vice-roms = pkgs.writeShellApplication {
            name = "koronisrift";
            text = ''
              export KORONISRIFT_ROM_DIR="''${KORONISRIFT_ROM_DIR:-${pkgs.vice}/share/vice/C64}"
              exec ${pkgs.lib.getExe self.packages.${system}.koronisrift} "$@"
            '';
          };

          koronisrift-win64 = win.win64;
          koronisrift-win64-zip = win.win64Zip;
          sdl3-wasm = wasm.sdl3Wasm;
          koronisrift-wasm = wasm.koronisriftWasm;
          arkos-sysroot = r36s.sysroot;
          sdl3-r36s = r36s.sdl3;
          koronisrift-r36s = r36s.r36s;
          koronisrift-r36s-portmaster = r36s.portmaster;
          koronisrift-r36s-portmaster-zip = r36s.portmasterZip;
        });

      apps = forLinux (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          source = pkgs.lib.fileset.toSource {
            root = ./.;
            fileset = pkgs.lib.fileset.unions [ ./CMakeLists.txt ./src ./tests ./third_party ./mk ];
          };
          win = import ./nix/windows.nix { inherit pkgs version source; };
          wasm = import ./nix/wasm.nix {
            inherit pkgs version source;
            sdlSrc = pkgs.sdl3.src;
            sdlVersion = pkgs.sdl3.version;
          };
        in {
          koronisrift-win64 = win.win64App;
          koronisrift-wasm = wasm.serveApp;
        });

      devShells = forLinux (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
        in {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.koronisrift ];
            # For --vr with a program from build/
            shellHook = ''
              export LD_LIBRARY_PATH=${openxrLibraryPath pkgs}''${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
            '';
          };
        });
    };
}
