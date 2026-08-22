# Solar Tracker RP2040

Rastreador solar de eixo único em Raspberry Pi Pico W, sobre FreeRTOS. Faz uma
varredura de 180° medindo a luminosidade a cada passo, retorna ao ângulo de maior
incidência e publica o estado num display OLED e numa página HTTP servida pela
própria placa.

Trabalho de conclusão da **Residência em Sistemas Embarcados — EmbarcaTech / IFCE**.

---

## O problema

Um painel fotovoltaico fixo perde geração porque o ângulo de incidência do sol
muda ao longo do dia. Rastrear o sol recupera parte dessa perda.

O jeito convencional usa **dois ou mais sensores** de luz em lados opostos de um
divisor: comparando as leituras, o controlador sabe *para qual lado* girar e
corrige continuamente. Este projeto tinha **um único sensor** disponível — e um
sensor não dá direção, só intensidade no ponto onde está.

## A solução: varredura e retorno

Sem informação de direção, a estratégia foi trocar controle contínuo por **busca
exaustiva periódica**, num ciclo de três estados:

| Estado | O que acontece |
| --- | --- |
| `SCANNING` | O servo percorre 0° → 180° em passos de 5°, aguardando estabilização e lendo o lux em cada posição. O maior valor e seu ângulo ficam guardados |
| `RETURNING` | O servo volta ao ângulo de maior incidência e permanece nele |
| `MANUAL` | Posicionamento direto por joystick, para calibração |

São 37 amostras por varredura. É a decisão de engenharia central do projeto, e
tem custo real: a varredura leva tempo, gasta energia movendo o servo por todo o
curso, e entre duas varreduras o painel fica parado. Em troca, funciona com o
hardware disponível e dispensa calibração diferencial entre sensores.

## Arquitetura

Três tarefas do FreeRTOS, comunicando por **fila de comandos** — o botão físico
e a página web enfileiram comandos, e só a tarefa de controle age sobre o servo.
Isso evita que dois caminhos de entrada disputem o atuador.

| Tarefa | Prioridade | Stack | Responsabilidade |
| --- | --- | --- | --- |
| `wifi_task` | 1 | 4096 | Conexão, servidor TCP na porta 80 e página de status |
| `control_task` | 1 | 2048 | Máquina de estados, varredura, servo e display |
| `button_task` | 2 | 1024 | Botão físico com antirrebote, enfileira comando |

```
solartrack.c            alvo compilado: tarefas, fila, maquina de estados, servidor HTTP
lib/BH1750/             driver do sensor de luminosidade (I2C)
lib/SSD1306/            driver do display OLED (I2C) e fonte 6x8
FreeRTOSConfig.h        configuracao do escalonador
lwipopts.h              configuracao da pilha de rede
CMakeLists.txt          build (alvo unico: solartrack)
secrets.h.example       modelo das credenciais de Wi-Fi

mais_proximo.c          versao anterior, bare-metal, sem RTOS — fora do build
_root_servo_joystick.c  experimento de controle manual — fora do build
```

Os dois últimos ficaram no repositório como registro do caminho até a versão
final. Não entram no `add_executable`.

## Hardware e pinagem

| Componente | Interface | Pinos |
| --- | --- | --- |
| Raspberry Pi Pico W | — | RP2040 + CYW43 (Wi-Fi) |
| BH1750 (luminosidade) | I²C0, endereço `0x23` | SDA `GP0`, SCL `GP1` |
| SSD1306 (OLED) | I²C1 | SDA `GP14`, SCL `GP15` |
| Servo | PWM, 600–2600 µs em período de 20 ms | `GP2` |
| Joystick (eixo X) | ADC canal 0 | `GP26` |
| Botão de início | GPIO | `GP5` |
| LED verde | GPIO, comandado pela página web | `GP11` |

A leitura do joystick passa por média móvel exponencial (α = 0,15) para não
transferir o ruído do ADC direto para o servo.

## Interface web

Conectado ao Wi-Fi, o Pico W sobe um servidor TCP em lwIP na porta 80 e serve uma
página com o lux instantâneo, o lux máximo registrado e o ângulo atual. A página
também liga e desliga o LED verde — prova de comando na direção oposta, do
navegador para o microcontrolador. O IP obtido aparece no OLED.

## Como compilar

Requer o [Pico SDK](https://github.com/raspberrypi/pico-sdk) e o
[kernel do FreeRTOS](https://github.com/FreeRTOS/FreeRTOS-Kernel).

Credenciais de Wi-Fi ficam fora do controle de versão:

```bash
cp secrets.h.example secrets.h
```

Preencha `WIFI_SSID` e `WIFI_PASSWORD`. O `secrets.h` está no `.gitignore`.

Aponte o kernel do FreeRTOS por variável de ambiente ou na linha do CMake:

```bash
mkdir build && cd build
```

```bash
cmake .. -DFREERTOS_KERNEL_PATH=/caminho/para/FreeRTOS-Kernel && make -j4
```

Grave o `solartrack.uf2` segurando BOOTSEL ao conectar a placa.

## Limitações conhecidas

Registrando com honestidade o que este projeto **não** faz — saber onde uma
solução para é parte de tê-la construído.

- **Um eixo só.** Rastreia azimute; a elevação é fixa. Um segundo servo cobriria.
- **Sem medição de ganho.** O rastreamento funciona, mas não houve medição
  comparativa de geração contra um painel fixo. Sem esse número não se pode
  afirmar que o sistema se paga — o servo consome energia, e varrer o curso
  inteiro consome mais.
- **Varredura de curso completo.** Percorrer 180° a cada ciclo é desnecessário
  depois da primeira convergência: o sol se move devagar, e uma busca local em
  torno do último melhor ângulo gastaria uma fração da energia.
- **Passo de 5°.** Limita a resolução angular do resultado a 5°. Um refino fino
  em torno do máximo grosseiro resolveria sem custo proporcional.
- **Wi-Fi por compilação.** Trocar de rede exige recompilar. Um portal de
  configuração em modo AP resolveria.

## Próximos passos

- Medir geração com e sem rastreamento no mesmo dia e calcular o ganho líquido,
  descontando o consumo do sistema
- Substituir a varredura completa por busca local em janela ao redor do último ótimo
- Refino fino de 1° em torno do máximo encontrado na varredura grosseira
- Adicionar o segundo eixo
- Registrar as leituras ao longo do dia para levantar a curva de incidência

## Licença

MIT — veja [LICENSE](LICENSE).
