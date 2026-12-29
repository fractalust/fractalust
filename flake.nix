# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>

{
  description = "Fractalust: Koronis Rift, Rescue on Fractalus! and The Eidolon (C64) for Linux, Windows, WebAssembly and R36S";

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
          default = self.packages.${system}.fractalust;

          # Needs --rom-dir or $FRACTALUST_ROM_DIR
          fractalust = pkgs.stdenv.mkDerivation {
            pname = "fractalust";
            inherit version;
            src = source;
            nativeBuildInputs = [ pkgs.cmake pkgs.ninja ];
            buildInputs = [ pkgs.sdl3 pkgs.openxr-loader pkgs.libglvnd ];
            doCheck = true;
            postFixup = ''
              patchelf --add-rpath ${openxrLibraryPath pkgs} $out/bin/fractalust
            '';
            meta.mainProgram = "fractalust";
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
          fractalust-win64 = win.win64App;
          fractalust-wasm = wasm.serveApp;
        });

      devShells = forLinux (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
        in {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.fractalust ];
            # For --vr with a program from build/
            shellHook = ''
              export LD_LIBRARY_PATH=${openxrLibraryPath pkgs}''${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}
            '';
          };
        });
    };
}
