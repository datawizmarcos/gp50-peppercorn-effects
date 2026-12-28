# GP-50 Peppercorn effects

Efeitos de áudio customizados para o Valeton GP-50, escritos para o SDK do
[Peppercorn](https://github.com/sfranjou/Peppercorn). Só código-fonte: o repositório
não contém firmware da Valeton nem imagens geradas a partir dele.

| Efeito | Bloco | Parâmetros | O que faz |
| --- | --- | --- | --- |
| `autopan_stereo` (AutoPan) | EQ | Rate 0,1–10 Hz, Amount, Waveform | Auto-pan estéreo equal-power; Waveform vai de seno a quadrada (bordas ≥ 5 ms, sem clique). Centro em ganho 1. |
| `verb_pan` (Verb Pan) | RVB | Mix, Decay, Diffusion, Damp, Freeze, Rate, Amount, Waveform | Cloud Verb do Peppercorn seguido do AutoPan: reverb + pan estéreo num efeito só. |
| `stereo_probe` (Stereo Probe) | RVB | Step 0,5–3 s | Diagnóstico: alterna L → R → centro para provar que a saída do bloco é estéreo. |

`prototype/` tem o primeiro protótipo do AutoPan em C++ portátil (header-only), com testes.

## O que criamos

1. **AutoPan em C++ portátil** (`prototype/`): primeiro protótipo do algoritmo, com lei de pan
   equal-power, morph seno → quadrada por `tanh` e suavização dos parâmetros.
2. **AutoPan para o Peppercorn** (`effects/autopan_stereo`): o mesmo algoritmo portado para o
   SDK, no bloco EQ, reaproveitando o programa de coprocessador do `auto_pan` do Peppercorn.
   Começou com 4 knobs e ficou com 3 (Rate, Amount, Waveform), porque o GP-50 tem três knobs
   físicos. O nome no pedal é "AutoPan" porque os nomes cortam por volta de 13 caracteres.
3. **Stereo Probe** (`effects/stereo_probe`): efeito de teste para descobrir se a saída do bloco RVB
   é estéreo. No pedal, o som andou entre L e R, e isso confirmou que é.
4. **Verb Pan** (`effects/verb_pan`): o Cloud Verb do Peppercorn com o AutoPan na saída. Assim dá
   para ter pan estéreo depois do MOD e do DLY sem perder o reverb.

Resultados no pedal: o AutoPan funcionou (firmware Z1.1.0a) e o Stereo Probe confirmou o
estéreo no RVB (Z1.1.0b). O Verb Pan foi gerado (Z1.1.0c), mas ainda falta ouvi-lo no pedal.

## Por que esses blocos

A cadeia do GP-50 é fixa: NR → PRE → DST → AMP → CAB → EQ → MOD → DLY → RVB → NS.
DST, AMP, CAB e EQ rodam no coprocessador; MOD e DLY (ARM) leem só o canal esquerdo e
devolvem mono. O estéreo sobrevive no EQ (último estágio do coprocessador) e no RVB
(confirmado no pedal com o Stereo Probe).

## Testes nativos

Da raiz de um clone do Peppercorn, com este repositório em `../gp50-peppercorn-effects`:

```sh
E=../gp50-peppercorn-effects/effects
clang -std=c11 -Wall -Wextra -Werror -I sdk/sdk/include -I $E/autopan_stereo $E/autopan_stereo/test_autopan_stereo.c -o /tmp/t1 -lm && /tmp/t1
clang -std=c11 -Wall -Wextra -Werror -I sdk/sdk/include -I $E/verb_pan       $E/verb_pan/test_verb_pan.c             -o /tmp/t2 -lm && /tmp/t2
clang -std=c11 -Wall -Wextra -Werror -I sdk/sdk/include -I $E/stereo_probe   $E/stereo_probe/test_stereo_probe.c     -o /tmp/t3 -lm && /tmp/t3
```

## Gerar o firmware

```sh
firmware/build_custom.sh "/caminho/Valeton GP-50 V1.1.0.bin" <nds32-prefix> <liblzo2.dylib> <arm-gnu-14.2.rel1/bin> \
  Z1.1.0c ../gp50-peppercorn-effects/effects/autopan_stereo ../gp50-peppercorn-effects/effects/verb_pan
```

- As pastas dos efeitos **não** podem ficar dentro de `firmware/user_effects/` do Peppercorn: ali o
  script as trata como substituição de um efeito embutido e não as adiciona.
- O build só passa nas checagens de integridade com o **Apple clang 17.0.0 (clang-1700.6.4.2)** do
  **Xcode 26.3**. Com ele, `firmware/build.sh` reproduz o Peppercorn A1.1.0j oficial byte a byte
  (SHA-256 `688cd450…`). Apple clang 21 (Xcode 27), clang 17 do Xcode 16.4 e LLVM 19 falham em
  `stock GR requires the reviewed MOD154 ARM region`. Não é preciso instalar o Xcode 26.3: basta
  extrair o `.xip` e pôr o `clang` dele no `PATH` só durante o build.
- Demais ferramentas: Arm GNU Toolchain 14.2.rel1, nds32le-elf GCC 16.2.0 + binutils 2.47
  (`sdk/sdk/NDS_TOOLCHAIN.md`), liblzo2, Python 3.11+.
- O script imprime o caminho do `.bin` e o SHA-256. `Z1.1.0c` é a versão que aparece no pedal
  (formato `X1.1.0Y`, só o primeiro e o último caractere são livres).

## Instalar no pedal

1. Faça backup dos presets no Valeton Suite.
2. Feche qualquer editor web conectado ao pedal. No Valeton Suite, comece uma atualização de
   firmware e escolha o `.bin` gerado. Mantenha o pedal conectado até terminar.
3. Em Global settings → About, confira se a versão mostrada é a do build (ex.: `Z1.1.0c`).
4. Escolha o efeito no pedal. O Valeton Suite não conhece efeitos novos, então eles não aparecem
   na lista do editor dele.
   - **AutoPan**: bloco EQ.
   - **Verb Pan** e **Stereo Probe**: bloco RVB.
   - Ouça em estéreo, com fone ou com as duas saídas.
5. Efeitos sem medição de CPU recebem uma margem conservadora. O CPU pode mostrar `?`, e cadeias
   pesadas podem dar "CPU FULL" antes da hora.

**Para voltar:** instale o firmware oficial V1.1.0 pelo mesmo caminho. Os passos de recuperação
estão no `sdk/INSTALL_AND_RECOVER.md` do Peppercorn. Este firmware não foi revisado pelo autor
do Peppercorn, então o uso é por sua conta.

## Créditos

`program.py` do AutoPan é cópia do `sdk/effects/auto_pan` do Peppercorn (MIT). O tanque do
Verb Pan vem do Cloud Verb do Peppercorn, port do reverb do Mutable Instruments Clouds
(Copyright 2014 Emilie Gillet, MIT; aviso mantido no `verb_pan.c`).
