pkgname=basma
pkgver=1.0.0
pkgrel=2
pkgdesc="Image viewer with adjustments, crop and batch processing (بسمة)"
arch=('x86_64' 'aarch64')
url="https://github.com/helwan-apps/basma"
license=('custom')
depends=('sdl2' 'sdl2_image' 'sdl2_ttf' 'libexif' 'fontconfig' 'ttf-font' 'zenity' 'hicolor-icon-theme')
makedepends=('git' 'pkgconf')
optdepends=('wl-clipboard: copy/paste on Wayland'
            'xclip: copy/paste on X11'
            'librsvg: SVG window icon'
            'libwebp: WebP images'
            'libtiff: TIFF images')
source=("$pkgname::git+$url.git")
sha256sums=('SKIP')

pkgver() {
  cd "$pkgname"
  printf '1.0.0.r%s.g%s' "$(git rev-list --count HEAD)" "$(git rev-parse --short HEAD)"
}

build() {
  make -C "$pkgname"
}

package() {
  make -C "$pkgname" DESTDIR="$pkgdir" PREFIX=/usr install
}
