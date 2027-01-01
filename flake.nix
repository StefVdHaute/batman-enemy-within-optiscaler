{
  description = "OptiScaler compatibility layer for Batman: The Enemy Within";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/f4a03c008967841f2a0b3cb7c436fc6fc31671f6";

  outputs = { nixpkgs, ... }:
    let
      pkgs = nixpkgs.legacyPackages.x86_64-linux;
      mingw = pkgs.pkgsCross.mingwW64;
    in {
      devShells.x86_64-linux.default = pkgs.mkShellNoCC {
        packages = [ mingw.stdenv.cc pkgs.vkd3d pkgs.zip ];
        MINGW_LDFLAGS = "-L${mingw.windows.mcfgthreads.out}/lib";
      };
    };
}
