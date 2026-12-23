# Meruem Switch

Meruem Switch e o app homebrew do Meruem para Nintendo Switch. Ele permite ler
mangas, HQs e livros da plataforma Meruem diretamente no console, com login,
favoritos, continuar lendo, leitura offline/local, zoom por toque e
atualizacoes pelo proprio app.

O objetivo e simples: levar a experiencia do Meruem para o Switch de forma
pratica, leve e acessivel.

> O app nao e distribuido pela Nintendo e nao esta na eShop. Ele e um homebrew
> em formato `.nro` e precisa de um Switch preparado para abrir o Homebrew Menu.

## Demonstracao

<p align="center">
  <img src="docs/media/hero-tv.gif" width="560" alt="Catalogo do Meruem rodando no modo TV (dock)">
  <br><sub>Catalogo no modo TV (dock).</sub>
</p>

<p align="center">
  <img src="docs/media/shot-catalog.jpg"  width="30%" alt="Catalogo no modo portatil">
  <img src="docs/media/shot-reader.jpg"   width="30%" alt="Leitor de mangas">
  <img src="docs/media/shot-chapters.jpg" width="30%" alt="Lista de capitulos">
  <br><sub>Catalogo (portatil) &middot; leitor &middot; lista de capitulos.</sub>
</p>

<p align="center">
  <img src="docs/media/catalog.gif" width="40%" alt="Navegacao pelo catalogo no modo portatil">
  <br><sub>Navegacao pelo catalogo no modo portatil.</sub>
</p>

## Para Usuarios

Baixe a versao mais recente em:

[Releases do Meruem Switch](https://github.com/Tonsoaresmt/meruem-switch/releases/latest)

Arquivo necessario:

```text
Meruem.nro
```

Instalacao resumida:

1. Baixe `Meruem.nro`.
2. Copie para o SD em `sdmc:/switch/Meruem/Meruem.nro`.
3. Abra o Homebrew Menu no Switch.
4. Inicie o Meruem.
5. Entre com sua conta Meruem para areas online, ou use Offline/Local para ler
   arquivos ja salvos no SD.

Guia completo: [docs/INSTALL.md](docs/INSTALL.md)

Leitura de arquivos proprios no SD: [docs/LOCAL.md](docs/LOCAL.md)

## Acesso e Assinatura

O Meruem Switch usa a conta da plataforma Meruem. Usuarios gratuitos podem ter
limites diarios de leitura. Para leitura sem limite, e necessario ter uma
assinatura ativa do Meruem.

O plano de entrada parte de **R$ 6,90 por 3 meses** para liberar leitura sem
limite na area escolhida, conforme os planos disponiveis na plataforma.

Esse valor e mantido baixo de proposito: a ideia e deixar o projeto acessivel
para mais leitores e, ao mesmo tempo, ajudar a manter a plataforma, o
armazenamento, o trafego, as melhorias e a manutencao continua do Meruem online.

Os valores e areas liberadas podem mudar conforme os planos ativos no site. Em
caso de duvida, consulte a tela de planos dentro do Meruem.

## Recursos

- Catalogo de mangas, HQs e livros.
- Login com conta Meruem.
- Favoritos e prateleira sincronizados.
- Continuar lendo.
- Em Continuar lendo, use Remover na linha ou `-` no controle. O progresso
  e os downloads ficam no SD; o item volta quando uma pagina abrir de novo.
- Area Baixados para capitulos do Meruem salvos no SD.
- Area Local para CBZ e pastas de imagens do proprio usuario no SD.
- Area Livros para baixar e ler PDF/EPUB do Meruem no SD do Switch.
- Pasta local `sdmc:/Livros` para PDF/EPUB do proprio usuario no dispositivo.
- Modo noturno em PDF/EPUB para reduzir brilho de paginas brancas.
- Ultima area usada lembrada ao reabrir o app.
- Catalogo online com variacao de pagina inicial para descobrir obras novas.
- Modo capas e modo lista.
- Ordem de capitulos: mais antigos ou mais novos primeiro.
- Leitura por controle ou touch.
- Toque lateral para avancar/voltar pagina.
- Zoom por pinca.
- Arraste para mover imagem com zoom.
- Proximo capitulo automatico.
- Atualizacao do `.nro` pelo proprio app.
- Outros apps do desenvolvedor: baixe Nplay diretamente no SD,
  sem login ou assinatura Meruem. Na tela inicial, toque no primeiro botao
  ou pressione `-`. Tambem disponivel em Conta e ajustes > Outros apps.

## Baixar Nplay sem conta Meruem

1. Abra o Meruem e toque em **Outros apps: baixar Nplay (sem login)**,
   ou pressione `-` no controle.
2. Escolha **Baixar Nplay** e confirme a versao/tamanho.
3. Aguarde o download e a verificacao. `B`/`+` ou **Cancelar** interrompe.
4. Feche o Meruem e abra **Nplay** no Homebrew Menu.

O arquivo e salvo em `sdmc:/switch/Nplay/Nplay.nro`. O download consulta
sempre a release estavel de `Tonsoaresmt/nplay-switch`, valida TLS, tamanho,
formato NRO e SHA-256 antes de substituir o aplicativo. Uma copia anterior
fica em `Nplay.nro.bak`. Contas, planos e dados dos dois apps sao independentes.

## Formatos Suportados

O Meruem Switch foi feito para conteudo entregue como paginas de imagem e,
na area Livros, tambem abre PDF/EPUB vindos do Meruem.

Suportado:

- CBZ;
- CBR, quando disponivel como paginas de imagem;
- mangas e HQs compativeis com leitura por paginas;
- Manhwa/Webtoon em tiras verticais dentro de `.cbz` ou pastas de imagens;
- PDF/EPUB online pela area Livros;
- CBZ local direto do SD;
- PDF/EPUB local direto do SD pela area Local;
- pastas locais com imagens `.jpg`, `.jpeg`, `.png`, `.webp` ou `.bmp`.

Nao suportado no app do Switch por enquanto:

- livros de texto;
- CBR local aberto direto do SD.

Para livros do proprio usuario, coloque PDF/EPUB em `sdmc:/Livros` ou escolha
uma pasta local em Conta.

## Controles Principais

Catalogo:

- `A`: abrir obra/capitulo;
- Arraste a grade ou lista para rolar; segure o direcional para percorrer o acervo;
- `X`: alternar entre capas e lista; quando ha busca ativa, limpa a busca;
- `Y`: trocar area;
- `L/R`: pagina anterior/proxima;
- `B`: voltar ou ir para continuar lendo.

Leitor:

- `A` ou toque na direita: proxima pagina;
- toque na esquerda: pagina anterior;
- `L/R`: trocar pagina;
- `-` ou toque em **Pagina** no topo: ir direto a uma pagina ou salvar, abrir
  e remover um marcador por capitulo/livro. O marcador fica no SD, separado
  do progresso de leitura e dos downloads;
- pinca com dois dedos: zoom;
- arrastar com um dedo: mover imagem quando esta com zoom;
- `B`: voltar;
- `Y`: em PDF/EPUB, alterna tamanho do texto/zoom;
- `X`: em PDF/EPUB, alterna modo noturno/claro;
- `ZL/ZR`: girar tela.

Na tela da obra, `R` ou o botao de atalho comeca, retoma ou abre o proximo
item nao lido. Use Esquerda ou toque no filtro para ver **Em andamento**,
**Nao lidos** ou **Baixados**. Nas tiras altas, continue arrastando para ler
a proxima tira assim que ela estiver pronta.

Downloads de mangas e HQs seguem em segundo plano. Em **Baixados**, use
`R` ou toque para pausar/retomar e veja o espaco livre no SD. A fila e da
sessao; ao reabrir, solicite o download novamente para completar o que falta.
PDF/EPUB continuam sendo baixados ao abrir.

## Atualizacoes

Quando uma nova versao e publicada no GitHub Releases, o app pode avisar no boot
e baixar o novo `Meruem.nro` automaticamente.

Se preferir atualizar manualmente, baixe a release mais recente e substitua o
arquivo no SD.

Mais detalhes: [docs/UPDATES.md](docs/UPDATES.md)

## Changelog

Historico de versoes em [CHANGELOG.md](CHANGELOG.md). A versao mais recente fica
sempre em [Releases](https://github.com/Tonsoaresmt/meruem-switch/releases/latest).

## Aviso

Este projeto e independente e nao possui afiliacao com Nintendo, Komga ou outros
servicos de terceiros. Use apenas com conteudo que voce tem direito de acessar.
