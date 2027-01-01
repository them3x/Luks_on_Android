<div align="center">

[![English](https://img.shields.io/badge/lang-English-lightgrey?style=for-the-badge)](README.md)
[![Português](https://img.shields.io/badge/lang-Portugu%C3%AAs-2188ff?style=for-the-badge)](README.pt.md)

</div>

# android-luks-fde

Cifra o `/data` e o `/cache` de um Android **de fábrica** com **LUKS2** (AES-256-XTS + Argon2id), desbloqueado por uma **senha digitada num teclado próprio no boot** — mantendo o File-Based Encryption (FBE) do próprio Android por cima.

Tudo é feito por um **overlay de `init_boot` do Magisk**: sem recompilar kernel, e sem mexer em `vbmeta`, `dm-verity`, `super` ou na cadeia de boot. Os containers LUKS substituem a criptografia de metadados `dm-default-key` do Android e ficam *embaixo* do FBE, então as chaves por-arquivo amarradas ao TEE são preservadas.

<div align="center">
  <a href="docs/ARCHITECTURE.md"><img src="docs/architecture.png" alt="Arquitetura: fluxo de boot e camadas de criptografia" width="840"></a>
</div>

## Recursos

- **UI de boot própria (`luksui`)** — teclado QWERTY completo renderizado via DRM page-flip, com multitouch lido direto do evdev. Sem compositor, sem console de framebuffer, sem recovery.
- **`cryptsetup` estático** (musl + OpenSSL, Argon2 embutido) rodando no init cedo.
- **Fail-closed** — senha errada nunca boota; qualquer erro trava na tela em vez de cair num estado sem criptografia.
- **Um prompt por boot**, e só pede de novo quando a senha está errada (repete até acertar).
- **Conversor destrutivo in-place** — formata e cifra `/data` + `/cache` e reinicia no fluxo de desbloqueio.

## Como funciona

1. Um overlay do Magisk injeta um `init.rc` com dois hooks: `bind` (no `init`) e `prompt` (no `post-fs`).
2. O `bind` troca o fstab por um que aponta `/data` e `/cache` pros alvos device-mapper do LUKS e remove o `keydirectory=` (criptografia de metadados), **mantendo** o `fileencryption=` (FBE).
3. O `prompt` mostra o `luksui`, lê a senha, faz `cryptsetup luksOpen` nos dois containers, e deixa o `late-fs` montá-los.
4. O FBE continua rodando *dentro* do `/data` sobre LUKS, então as chaves por-arquivo seguem amarradas ao TEE.

## Documentação

- [Arquitetura](docs/ARCHITECTURE.md) — diagramas do fluxo de boot e das camadas de criptografia.
- [Passo a passo](docs/PASSO-A-PASSO.md) — refazer tudo do zero (itens específicos do aparelho marcados).
- [Build](docs/BUILD.md) — como o `cryptsetup` e o `luksui` estáticos são compilados.

## Status

Funcionando de ponta a ponta num **realme Note 60x (RMX3938)** — Unisoc `ums9230_latte` (Tiger T612), Android 16.

Todo o desenvolvimento e os testes no aparelho foram feitos com o **Claude Opus 4.8**.

## ⚠️ Portabilidade / segurança

Isto é **específico do aparelho por natureza**. Nomes de partição, painel e topologia DRM, faixas de coordenada do touch, tamanho do `init_boot` e o fstab mudam a cada device — leia as notas de portabilidade antes de gravar qualquer coisa em outro hardware.

- **Não há fastboot** neste SoC: recuperação é **só por BROM** (`spd_dump`). Guarde as imagens de fábrica e um `init_boot` bom antes de começar.
- **Desative o OTA.** Uma atualização do sistema regrava `init_boot`/`vbmeta` e te tranca pra fora do volume LUKS.
- A senha **nunca é guardada** em lugar nenhum. Se esquecer, os dados se perdem — não há backdoor.

## Licença

Sob a **GNU General Public License v3.0** — veja [LICENSE](LICENSE).

## Aviso

Para pesquisa e uso pessoal. Gravar imagens de boot e cifrar um aparelho em uso pode brickar ou destruir dados. Você faz isso por sua conta e risco.
