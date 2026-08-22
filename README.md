# Solar Tracker RP2040

Rastreador solar de eixo único em Raspberry Pi Pico W. Faz uma varredura de
180°, mede a luminosidade a cada passo e retorna ao ângulo de maior incidência.
Mostra o estado num display OLED e serve uma página HTTP com os dados pela
rede Wi-Fi.

Trabalho de conclusão da **Residência em Sistemas Embarcados — EmbarcaTech / IFCE**.

---

## O problema

Um painel fotovoltaico fixo perde geração porque o ângulo de incidência do sol
muda ao longo do dia. Rastrear o sol recupera parte dessa perda.

A forma convencional de rastrear usa **dois ou mais sensores** de luz montados
em lados opostos de um divisor: comparando as leituras, o controlador sabe *para
qual lado* girar e faz correção contínua. Este projeto tinha **um único sensor**
disponível, e um sensor não dá direção — só intensidade no ponto onde está.

## A solução: varredura e retorno

Sem informação de direção, a estratégia adotada foi trocar controle contínuo por
**busca exaustiva periódica**:

1. O servo percorre de 0° a 180° em passos de 2°
2. A cada passo, aguarda a estabilização e lê a luminosidade em lux
3. O maior valor e o ângulo correspondente são guardados
4. No fim da varredura, o servo retorna ao ângulo de maior incidência e permanece nele

São 91 amostras por varredura. É a decisão de engenharia central do projeto, e
ela tem custo: a varredura leva tempo, gasta energia movendo o servo por todo o
curso, e entre duas varreduras o painel fica parado. Em troca, funciona com o
hardware que havia e não precisa de calibração diferencial entre sensores.

O código da varredura está em [`mais_proximo.c`](mais_proximo.c).

## Arquitetura

| Módulo | Responsabilidade |
| --- | --- |
| Varredura e controle | Percorre o curso, amostra o lux e reposiciona no melhor ângulo |
| Sensor | Driver do BH1750 por I²C — leitura bruta convertida para lux |
| Display | Estado atual no OLED SSD1306: lux instantâneo, lux máximo e ângulo |
| Servidor HTTP | Servidor TCP em lwIP na porta 80, servindo uma página com os dados |
| Modo manual | Posicionamento por joystick analógico, com filtro para suavizar o ruído do ADC |

```
solartrack.c            laço principal e inicialização
mais_proximo.c          varredura, servidor HTTP e página de status
_root_servo_joystick.c  controle manual por joystick
lib/BH1750/             driver do sensor de luminosidade (I²C)
lib/SSD1306/            driver do display OLED (I²C) e fonte 6x8
FreeRTOSConfig.h        configuração do escalonador
lwipopts.h              configuração da pilha de rede
secrets.h.example       modelo das credenciais de Wi-Fi
```

## Hardware e pinagem

| Componente | Interface | Pinos |
| --- | --- | --- |
| Raspberry Pi Pico W | — | RP2040 + CYW43 (Wi-Fi) |
| BH1750 (luminosidade) | I²C0, endereço `0x23` | SDA `GP0`, SCL `GP1` |
| SSD1306 (OLED) | I²C1 | SDA `GP14`, SCL `GP15` |
| Servo | PWM, 600–2600 µs em período de 20 ms | `GP2` |
| Joystick (eixo X) | ADC canal 0 | `GP26` |
| Botão de início | GPIO com pull-up | `GP5` |
| LED verde | GPIO, comandado pela página web | `GP11` |

## Interface web

Ao conectar no Wi-Fi, o Pico W sobe um servidor HTTP na porta 80 e serve uma
página com o lux instantâneo, o lux máximo registrado e o ângulo atual. A página
também permite ligar e desligar o LED verde, como prova de comando na direção
oposta — do navegador para o microcontrolador.

O IP obtido é exibido no OLED depois da conexão.

## Como compilar

Requer o [Pico SDK](https://github.com/raspberrypi/pico-sdk) e o kernel do
FreeRTOS, com `PICO_SDK_PATH` e `FREERTOS_KERNEL_PATH` no ambiente.

Antes de compilar, crie o arquivo de credenciais a partir do modelo:

```bash
cp secrets.h.example secrets.h
```

Preencha `WIFI_SSID` e `WIFI_PASSWORD` com a sua rede. O `secrets.h` está no
`.gitignore` e **não deve ser versionado**.

```bash
mkdir build && cd build
```

```bash
cmake .. && make -j4
```

Grave o `.uf2` gerado segurando BOOTSEL ao conectar a placa.

## Limitações conhecidas

Registrando com honestidade o que este projeto **não** faz, porque saber onde
uma solução para é parte de tê-la construído:

- **Um eixo só.** Rastreia azimute; a elevação é fixa. Um segundo servo cobriria isso.
- **Sem medição de ganho.** O rastreamento funciona, mas não houve medição
  comparativa de geração contra um painel fixo. Sem esse número não é possível
  afirmar que o sistema se paga — o servo consome energia, e a varredura completa
  consome mais.
- **Varredura de curso completo.** Percorrer 180° inteiros a cada ciclo é
  desnecessário depois da primeira convergência: o sol se move devagar e uma
  busca local em torno do último melhor ângulo bastaria, gastando uma fração da
  energia.
- **Credenciais de Wi-Fi por compilação.** Trocar de rede exige recompilar. Um
  portal de configuração em modo AP resolveria.

## Próximos passos

- Medir geração com e sem rastreamento no mesmo dia, e calcular o ganho líquido
  descontando o consumo do sistema
- Substituir a varredura completa por busca local com janela em torno do último ótimo
- Adicionar o segundo eixo
- Registrar as leituras ao longo do dia para levantar a curva de incidência

## Licença

MIT — veja [LICENSE](LICENSE).
