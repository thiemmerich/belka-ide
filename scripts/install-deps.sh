#!/usr/bin/env bash
set -euo pipefail

APT_PACKAGES="cmake ninja-build qt6-base-dev qt6-svg-dev qt6-l10n-tools qt6-tools-dev qt6-translations-l10n libqt6sql6-sqlite libgit2-dev libvterm-dev libgl-dev"
FEDORA_PACKAGES="cmake ninja-build qt6-qtbase-devel qt6-qtsvg-devel libgit2-devel libvterm-devel"
ARCH_PACKAGES="cmake ninja qt6-base qt6-svg libgit2 libvterm"
BREW_PACKAGES="cmake ninja pkg-config qt libgit2 libvterm"

assume_yes=0
for arg in "$@"; do
    case "$arg" in
        --yes) assume_yes=1 ;;
        -h|--help)
            echo "Uso: scripts/install-deps.sh [--yes]"
            echo "Sem --yes, só mostra o comando de instalação."
            exit 0
            ;;
        *)
            echo "Opção desconhecida: $arg" >&2
            exit 2
            ;;
    esac
done

if [[ "$(uname -s)" == "Darwin" ]]; then
    if ! command -v brew >/dev/null 2>&1; then
        echo "Homebrew não encontrado. Instale em https://brew.sh e rode de novo." >&2
        exit 1
    fi
    echo "Dependências para compilar a Belka IDE (Homebrew):"
    echo "  $BREW_PACKAGES"
    if [[ $assume_yes -eq 1 ]]; then
        echo "Instalando..."
        # shellcheck disable=SC2086
        brew install $BREW_PACKAGES
    else
        echo "Para instalar, rode:"
        echo "  brew install $BREW_PACKAGES"
        echo "Ou rode este script com --yes."
    fi
    exit 0
fi

if [[ ! -r /etc/os-release ]]; then
    echo "Não foi possível identificar a distribuição (/etc/os-release ausente)." >&2
    exit 1
fi

# shellcheck disable=SC1091
. /etc/os-release
family="${ID:-} ${ID_LIKE:-}"

if [[ " $family " == *" debian "* || " $family " == *" ubuntu "* ]]; then
    cmd="sudo apt-get install -y $APT_PACKAGES"
    echo "Dependências para compilar a Belka IDE (apt):"
    echo "  $APT_PACKAGES"
    if [[ $assume_yes -eq 1 ]]; then
        echo "Instalando..."
        # shellcheck disable=SC2086
        sudo apt-get install -y $APT_PACKAGES
    else
        echo "Para instalar, rode:"
        echo "  $cmd"
        echo "Ou rode este script com --yes."
    fi
    exit 0
fi

echo "Distribuição não suportada pelo script automático (ID=${ID:-desconhecido})."
echo "Pacotes equivalentes conhecidos:"
if [[ " $family " == *" fedora "* || " $family " == *" rhel "* ]]; then
    echo "  Fedora: $FEDORA_PACKAGES"
elif [[ " $family " == *" arch "* ]]; then
    echo "  Arch: $ARCH_PACKAGES"
else
    echo "  Fedora: $FEDORA_PACKAGES"
    echo "  Arch: $ARCH_PACKAGES"
fi
exit 1
