# Fluidez no Switch: validacao

Catalogo, busca, favoritos (listagem) e capitulos carregam fora da thread da
interface. Voltar ou trocar de area cancela a espera anterior. Se uma
atualizacao do mesmo recorte falhar, a lista ja carregada continua navegavel.

Na biblioteca, a grade e a lista acompanham o arrasto sem saltar linhas. O
direcional repete ao segurar; L/R continua mudando de pagina. Ate seis
paginas recentes ficam em memoria por tres minutos, separadas por area,
busca e Favoritos. Trocar de conta limpa o cache. As capas visiveis tem
prioridade; perto da proxima linha, o app adianta uma capa quando ha folga.

Paginas de manga, HQ e CBZ e capas sao decodificadas em segundo plano. A
pagina atual tem prioridade; as vizinhas sao adiantadas depois que ela fica
pronta. Ha ate dois pedidos de pagina e quatro de capa em paralelo, e o cache
de texturas do leitor tem um teto de 64 MiB. Arquivos fora dos limites geram
um erro na propria pagina, sem impedir tentar novamente ou avancar.

O progresso junta viradas proximas em uma gravacao no SD ate a proxima janela
de dois segundos e forca a gravacao ao sair normalmente do leitor. Uma copia
temporaria evita truncar o historico valido em caso de falha na gravacao.
Se o console for desligado a forca entre duas gravacoes, as ultimas viradas
podem nao ser recuperadas. Os marcadores sao gravados separadamente.

## Testes no PC

Execute na raiz do projeto, com Node.js e devkitPro:

```powershell
node tools/test_catalog_discovery.mjs
node tools/test_catalog_navigation.mjs
node tools/test_cover_priority.mjs
node tools/test_net_transport.mjs
node tools/test_continue.mjs
node tools/test_reading_choice.mjs
node tools/test_download_webtoon.mjs
node tools/test_download_queue.mjs
node tools/test_offline_files.mjs
node tools/test_reader_edges.mjs
node tools/test_reader_retry.mjs
node tools/test_apps_navigation.mjs
powershell -ExecutionPolicy Bypass -File tools/test_other_apps.ps1
& 'C:\devkitPro\msys2\usr\bin\gcc.exe' -std=c11 -O2 -Wall -Wextra -Werror -Iinclude source/page_image.c tools/test_page_image.c -o build/test_page_image.exe
& .\build\test_page_image.exe
powershell -ExecutionPolicy Bypass -File build.ps1 BUILD=build-release-navegacao TARGET=Meruem-test EXTRA_CFLAGS=-Werror
```

## Antes de publicar

- No Switch, teste Wi-Fi lento e modo aviao ao trocar de area, ao buscar e no
  meio de um capitulo. Confira a nova tentativa sem sair da pagina.
- Arraste rapido pelas capas, volte ao ponto anterior, toque numa capa
  parcialmente visivel e compare L/R ida e volta, no portatil e no dock.
- Leia um manga online, uma HQ baixada, um CBZ local, uma tira longa, um PDF e
  um EPUB. Teste toque, controles, girar, marcador e reabrir no mesmo ponto.
- Na obra, teste o atalho antes e depois de ler; alterne os filtros e confira
  se uma falha na ultima pagina nao marca o capitulo como concluido.
- Inicie downloads em duas obras, navegue durante a transferencia, pause,
  ligue o modo aviao e retome. Confira que paginas completas ficam no SD
  e que limpar a fila nao apaga os arquivos.
- Abra uma tira unica; antes do fim, ela deve aparecer em Em andamento.
  Depois de rolar ate o fim, ela deve constar como concluida. Toque e
  mantenha o dedo no fim para conferir que a contagem nao avanca durante o gesto.
- Num SD de teste, simule pagina incompleta no acervo offline. Ao pedir o
  download de novo, o app deve substituir a pagina invalida sem transferir
  as paginas boas e sem deixar arquivos parciais visiveis.
- Arraste entre duas tiras altas pre-carregadas nos dois sentidos. Em uma
  transicao para uma pagina normal, permanecem os controles comuns.
- Faca a mesma sessao na versao publicada e nesta build para comparar tempo de
  virada e bateria. O teste de PC nao mede desempenho no console.

O processamento de PDF/EPUB pelo MuPDF, o login e a instalacao de atualizacoes
nao foram movidos para segundo plano nesta rodada.
