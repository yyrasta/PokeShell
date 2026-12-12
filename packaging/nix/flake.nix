{
  description = "PokeShell: lightweight native Hyprland shell";
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      forAll = f: nixpkgs.lib.genAttrs systems (s: f nixpkgs.legacyPackages.${s});
    in {
      packages = forAll (pkgs: {
        default = pkgs.stdenv.mkDerivation {
          pname = "pokeshell";
          version = "0.1.0";
          src = ../..;
          nativeBuildInputs = with pkgs; [ cmake ninja pkg-config wayland-scanner ];
          buildInputs = with pkgs; [ wayland wayland-protocols libxkbcommon pango cairo
                                     fontconfig systemd libpulseaudio pam tomlplusplus stb librsvg ];
          doCheck = true;
        };
      });
    };
}
