# TEL420 - Hito 2: Clúster MPI para Optimización de Rutas de Recolección de Residuos Sólidos en Yacuiba

## 1. Descripción

Este repositorio contiene la implementación del **Hito 2** del proyecto final de la asignatura **TEL420 - Sistemas Paralelos**. El objetivo es construir la infraestructura base de un sistema paralelo que permita optimizar rutas de recolección de residuos sólidos en la ciudad de Yacuiba, Bolivia.

El entregable incluye:

- Un clúster contenerizado de **3 nodos** (1 maestro y 2 trabajadores) con Docker y Docker Compose.
- Una red virtual interna tipo `bridge` con direcciones IP estáticas.
- Acceso SSH sin contraseña entre los nodos mediante generación automática de llaves.
- Un programa secuencial de referencia para el problema del viajante de comercio (TSP) con medición de tiempo `T1`.
- Un programa MPI preliminar (*smoke test*) que verifica la comunicación entre los tres nodos.
- Datos sintéticos de puntos geográficos de Yacuiba.
- Scripts de compilación, ejecución y diagnóstico.

## 2. Arquitectura del clúster

| Nodo | Contenedor | Hostname | IP interna | Puerto SSH en el host | Rol |
|------|------------|----------|------------|-----------------------|-----|
| Maestro | `tel420-master` | `master` | `172.20.0.2` | `2222` | Orquesta `mpirun` |
| Trabajador 1 | `tel420-worker1` | `worker1` | `172.20.0.3` | `2223` | Ejecuta procesos MPI |
| Trabajador 2 | `tel420-worker2` | `worker2` | `172.20.0.4` | `2224` | Ejecuta procesos MPI |

- Red Docker: `tel420_cluster_net` (`bridge`, subred `172.20.0.0/16`).
- Imagen base: `ubuntu:22.04`.
- Software instalado: `openssh-server`, `openssh-client`, `openmpi-bin`, `libopenmpi-dev`, `build-essential`.
- Volumen compartido `tel420_ssh_keys` para intercambiar llaves públicas entre nodos.
- Los directorios `src/`, `data/`, `scripts/`, `config/` y `bin/` se montan como volúmenes para facilitar el desarrollo.

## 3. Estructura del proyecto

```text
Proyecto/
├── Dockerfile
├── docker-compose.yml
├── Makefile
├── README.md
├── .dockerignore
├── .gitignore
├── bin/
│   └── .gitkeep
├── config/
│   └── hostfile
├── data/
│   └── puntos_yacuiba.csv
├── scripts/
│   ├── build.sh
│   ├── cluster_status.sh
│   ├── compile.sh
│   ├── entrypoint.sh
│   ├── run_mpi.sh
│   └── run_seq.sh
├── src/
│   ├── parallel/
│   │   └── tsp_mpi.c
│   └── sequential/
│       └── tsp_seq.c
└── web/
    ├── index.html
    └── assets/
        ├── camion.png
        └── camion_2.png
```

## 4. Requisitos previos

- Docker Engine 20.10 o superior.
- Docker Compose v2 (`docker compose`).
- Al menos 4 GB de RAM y 2 GB de espacio libre.
- Conexión a Internet para construir la imagen por primera vez.
- Sistema operativo Linux, macOS o Windows con Docker Desktop.

Verificación:

```bash
docker --version
docker compose version
```

## 5. Clonación del repositorio

```bash
git clone <URL_DEL_REPOSITORIO> tel420-hito2
cd tel420-hito2
```

Si el proyecto se entrega como archivo comprimido, descomprímalo y acceda al directorio:

```bash
unzip tel420-hito2.zip
cd Proyecto
```

Si los scripts perdieron el permiso de ejecución, restáurelo:

```bash
chmod +x scripts/*.sh
```

## 6. Levantamiento del clúster

Construya la imagen del clúster:

```bash
docker compose build
```

Inicie los tres nodos en segundo plano:

```bash
docker compose up -d
```

Como atajo, puede construir y levantar el clúster en un solo paso:

```bash
docker compose up -d --build
```

Verifique el estado de los contenedores:

```bash
docker compose ps
```

Debe observar los tres servicios en estado `running` o `healthy`. Los nodos tardan unos segundos en generar sus llaves SSH y sincronizarlas.

También puede ejecutar el diagnóstico integrado:

```bash
bash scripts/cluster_status.sh
```

Este script muestra los contenedores, las direcciones IP asignadas y prueba la conexión SSH desde `master` hacia `worker1` y `worker2`.

### Verificación manual de la red y SSH

```bash
docker compose exec master bash -lc 'getent hosts master worker1 worker2'
docker compose exec master bash -lc 'ssh worker1 hostname && ssh worker2 hostname'
```

La salida esperada es:

```text
worker1
worker2
```

## 7. Compilación

Con el clúster en ejecución, compile ambos programas dentro del nodo maestro:

```bash
bash scripts/build.sh
```

El script ejecuta `make clean && make all` dentro de `/app` y muestra los binarios generados en `bin/`:

```text
bin/tsp_seq
bin/tsp_mpi
```

También puede compilar manualmente desde una shell del maestro:

```bash
docker compose exec master bash
cd /app
make
```

## 8. Ejecución de la versión secuencial (T1)

Ejecute el programa secuencial con el archivo de datos por defecto:

```bash
bash scripts/run_seq.sh
```

O indique otro archivo CSV:

```bash
bash scripts/run_seq.sh data/puntos_yacuiba.csv
```

Salida esperada (los tiempos varían según el hardware):

```text
============================================================
 TSP secuencial - Recoleccion de residuos solidos (Yacuiba)
============================================================
 Archivo de datos  : data/puntos_yacuiba.csv
 Puntos cargados   : 20
  Metodo            : vecino mas cercano + 2-opt por tiempo con semaforos

------------------------------------------------------------
 Ruta encontrada (deposito -> ... -> deposito):
   [ 0] id=0   Deposito Central                 (-22.037000, -63.677000)
   [ 1] id=1   Barrio San Jose                  (-22.033100, -63.681200)
   ...
   [20] regreso al deposito (id=0)
------------------------------------------------------------
  Distancia total   : 10.783978 km
  Semaforos         : 20 (720 s espera efectiva)
  Tiempo total est. : 132.88 min
  Pasadas 2-opt     : 6

============================================================
=== TIEMPO DE EJECUCIÓN ===
Tiempo Secuencial (T1): 0.0001 segundos
Tiempo Secuencial (T1): 0.053778 milisegundos
 JSON exportado    : web/data/ruta_resultado.json
============================================================
```

La medición de `T1` utiliza `clock_gettime(CLOCK_MONOTONIC)`, que es un reloj monotónico de alta resolución y no se ve afectado por ajustes del reloj del sistema. `T1` incluye la construcción de la matriz de distancias y la fase de optimización (vecino más cercano + 2-opt), pero excluye la lectura del archivo CSV.

La optimización ya no elige solo por distancia: cada arista incorpora semáforos estimados (`1.4` por km, redondeado y con mínimo `1` cuando el tramo supera `0.05` km), velocidad media de `25 km/h`, espera media de `45 s` por semáforo con probabilidad de parada del `80%` (espera efectiva de `36 s`) y `5 min` de servicio por parada. El criterio de selección es el tiempo total estimado; por eso la ruta óptima pasa a `10.783978 km / 132.88 min`. La tabla web muestra para cada candidata distancia, semáforos, espera y tiempo total, y el ETA incluye la espera acumulada hasta cada parada.

## 9. Ejecución del TSP paralelo MPI/OpenMP

El script actualiza primero la referencia secuencial (`web/data/ruta_resultado.json`) y después lanza el TSP paralelo con 3 procesos distribuidos entre los nodos:

```bash
bash scripts/run_mpi.sh
```

Para lanzar una cantidad distinta de procesos o de puntos:

```bash
bash scripts/run_mpi.sh 6 data/puntos_yacuiba.csv
```

El archivo `config/hostfile` y las opciones de OpenMPI se mantienen para ejecutar como `root` dentro de contenedores:

```bash
mpirun --allow-run-as-root \
  --hostfile /app/config/hostfile \
  --map-by node \
  --bind-to none \
  --mca btl ^openib \
  --oversubscribe \
  -np 3 /app/bin/tsp_mpi data/puntos_yacuiba.csv
```

Salida esperada (el orden de las líneas de ranks puede variar):

```text
[MPI] rank 0/3 | host=master
[MPI] rank 1/3 | host=worker1
[MPI] rank 2/3 | host=worker2

============================================================
 TSP paralelo MPI/OpenMP - Recoleccion de residuos solidos
============================================================
  Distancia total   : 10.783978 km
  Semaforos         : 20 (720 s espera efectiva)
  Tiempo total est. : 132.88 min
  Pasadas 2-opt     : 6

============================================================
=== TIEMPO DE EJECUCIÓN ===
Tiempo Paralelo (Tp) con 3 nodos: 0.0484 segundos
Tiempo Paralelo (Tp) con 3 procesos: 0.0484 segundos
Tiempo Secuencial (T1) de referencia: 0.0001 segundos
Speedup (T1/Tp)    : 0.0011x
Eficiencia         : 0.0%
[VERIFICACIÓN] ¡Éxito! La ruta paralela coincide exactamente con la solución óptima esperada, distancia mínima: 10.783978 km
 JSON de métricas  : web/data/metricas_cluster.json
============================================================
```

La verificación es correcta cuando la distancia paralela y el tiempo total estimado coinciden con la referencia secuencial dentro de una tolerancia de `1e-6`. `Tp` se mide con `MPI_Wtime()` como el máximo entre todos los ranks. Las métricas se exportan a `web/data/metricas_cluster.json` para que el panel web muestre valores reales.

## 10. Scripts disponibles

| Script | Descripción |
|--------|-------------|
| `scripts/build.sh` | Compila los programas dentro del nodo maestro. |
| `scripts/compile.sh` | Ejecuta `make clean && make all` dentro del contenedor. |
| `scripts/run_seq.sh` | Ejecuta el TSP secuencial en el nodo maestro. |
| `scripts/run_mpi.sh` | Refresca la referencia secuencial y ejecuta el TSP MPI con el número de procesos indicado. |
| `scripts/cluster_status.sh` | Muestra el estado del clúster, las IPs y prueba el acceso SSH. |
| `scripts/entrypoint.sh` | Inicializa SSH, genera llaves y arranca `sshd` en cada nodo. |

## 11. Formato de los datos

El archivo `data/puntos_yacuiba.csv` contiene coordenadas geográficas sintéticas alrededor de la ciudad de Yacuiba:

```csv
id,nombre,lat,lon
0,Deposito Central,-22.037000,-63.677000
1,Barrio San Jose,-22.033100,-63.681200
2,Barrio El Palmar,-22.041200,-63.673500
```

- `id`: identificador numérico del punto.
- `nombre`: nombre del punto de recolección.
- `lat`: latitud en grados decimales.
- `lon`: longitud en grados decimales.

Las distancias se calculan con la fórmula de Haversine y se expresan en kilómetros. El punto con `id=0` se utiliza como depósito de inicio y fin de la ruta.

## 12. Detalles de implementación

### Red y direccionamiento

La red `tel420_cluster_net` utiliza el driver `bridge` y la subred `172.20.0.0/16`. Cada contenedor tiene una IP estática asignada mediante `ipv4_address` en `docker-compose.yml`.

### SSH sin contraseña

En cada arranque, el script `scripts/entrypoint.sh`:

1. Genera un par de llaves RSA de 4096 bits propio del nodo si aún no existe.
2. Publica la llave pública en el volumen compartido `/ssh-keys/pubkeys`.
3. Espera las llaves públicas de los demás nodos.
4. Construye `authorized_keys` con todas las llaves recolectadas.
5. Configura el cliente SSH con `StrictHostKeyChecking no` para evitar confirmaciones interactivas.
6. Arranca `sshd`.
7. En el nodo maestro, espera a que los workers acepten conexiones SSH antes de finalizar.

La autenticación por contraseña está deshabilitada; solo se permite autenticación por llave pública.

### OpenMPI

El archivo `config/hostfile` define los tres nodos con dos slots cada uno:

```text
master slots=2
worker1 slots=2
worker2 slots=2
```

La opción `--map-by node` distribuye los procesos entre nodos y `--bind-to none` evita conflictos de afinidad dentro de los contenedores. `--mca btl ^openib` deshabilita InfiniBand, que no está disponible en este entorno, y fuerza el uso de TCP.

## 13. Solución de problemas

### El puerto 2222, 2223 o 2224 ya está en uso

Edite `docker-compose.yml` y cambie los puertos del host, por ejemplo:

```yaml
ports:
  - "12222:22"
```

### Error `Permission denied (publickey)` al usar SSH

1. Verifique que los tres contenedores estén en ejecución:

   ```bash
   docker compose ps
   ```

2. Revise los logs del nodo afectado:

   ```bash
   docker compose logs master
   docker compose logs worker1
   ```

3. Reinicie los servicios:

   ```bash
   docker compose restart
   ```

4. Si el problema persiste, elimine el volumen de llaves y vuelva a levantar el clúster:

   ```bash
   docker compose down -v
   docker compose up -d --build
   ```

### `mpirun` indica que no hay suficientes slots

El script ya incluye `--oversubscribe`. Si modifica el `hostfile`, ajuste la cantidad de slots o mantenga esta opción para permitir más procesos que slots disponibles.

### OpenMPI no puede comunicarse entre contenedores

Compruebe que los hostnames resuelvan a las IPs correctas:

```bash
docker compose exec master bash -lc 'getent hosts master worker1 worker2'
```

Si la interfaz de red no es `eth0`, agregue el parámetro correspondiente:

```bash
--mca btl_tcp_if_include eth0
```

### La compilación falla por falta de paquetes

Reconstruya la imagen sin caché:

```bash
docker compose build --no-cache
docker compose up -d
```

### Archivos de `bin/` propiedad de `root`

Si compiló dentro de los contenedores, los binarios pueden quedar propiedad de `root` en el host. Corrija los permisos:

```bash
sudo chown -R "$USER":"$USER" bin
```

## 14. Limpieza

Detener y eliminar los contenedores y la red:

```bash
docker compose down
```

Eliminar además el volumen de llaves SSH:

```bash
docker compose down -v
```

Eliminar contenedores, red, volumen e imagen local:

```bash
docker compose down -v --rmi local
```

## 15. Entregables del Hito 2

- [x] Clúster de 3 nodos con Docker Compose.
- [x] Red bridge interna con IPs estáticas `172.20.0.2`, `172.20.0.3` y `172.20.0.4`.
- [x] Contenedores Ubuntu con OpenSSH Server y OpenMPI.
- [x] Generación automática de llaves y acceso SSH sin contraseña.
- [x] Programa secuencial `src/sequential/tsp_seq.c` con medición de `T1` mediante `clock_gettime`.
- [x] Programa MPI/OpenMP `src/parallel/tsp_mpi.c` con TSP paralelo, `MPI_Wtime()` y verificación contra la referencia secuencial.
- [x] Datos sintéticos en `data/puntos_yacuiba.csv`.
- [x] Scripts de compilación, ejecución y diagnóstico.
- [x] Documentación de clonación, despliegue y ejecución.
- [x] Interfaz web interactiva de visualización con Leaflet.js.

## 16. Interfaz web de visualización (Leaflet.js)

La carpeta `web/` contiene un panel de monitoreo ligero que no requiere compilación ni dependencias adicionales. La interfaz incluye:

- Pestañas para alternar entre **Mapa de Rutas** y **Estadísticas del Clúster (MPI)**.
- Mapa interactivo centrado en Yacuiba, Bolivia (`-22.025, -63.682`).
- Marcadores numerados para las paradas del archivo `data/puntos_yacuiba.csv`.
- Polilínea con la ruta óptima exportada por el programa C en `web/data/ruta_resultado.json`, con respaldo calculado en el navegador.
- Icono personalizado del camión (`web/assets/camion.png`) con animación de recorrido.
- Relevo mecánico con `web/assets/camion_2.png`, despachado desde el Gobierno Autónomo Municipal de Yacuiba; si el archivo no estuviera disponible, la interfaz usa `camion.png` como respaldo.
- Estimación de residuos por barrio, selección automática/manual de camión según capacidad y telemetría de carga planificada.
- Ventanas emergentes con la imagen del camión, nombre del barrio, generación estimada de residuos, hora estimada y estado de la ruta.
- Panel de métricas reales (`T1`, `Tp`, speedup y eficiencia) leídas desde `web/data/metricas_cluster.json`; la telemetría de CPU permanece ilustrativa.

### Cómo abrir la interfaz localmente

Desde la raíz del proyecto, inicie un servidor HTTP simple:

```bash
python3 -m http.server 8000
```

Luego abra en el navegador:

```text
http://localhost:8000/web/
```

También puede usar otro puerto si el `8000` está ocupado:

```bash
python3 -m http.server 8080
```

y abrir `http://localhost:8080/web/`.

Para detener el servidor, presione `Ctrl+C` en la terminal.

### Notas

- Se recomienda abrir la interfaz mediante el servidor HTTP para que el navegador pueda leer `data/puntos_yacuiba.csv`. Si se abre directamente como archivo (`file://`), la página utiliza una copia de respaldo embebida de los mismos datos.
- La primera carga requiere conexión a Internet para descargar Leaflet desde el CDN y las teselas del mapa (CARTO/OpenStreetMap).
- `Tp`, speedup y eficiencia se leen de `web/data/metricas_cluster.json` después de ejecutar `scripts/run_mpi.sh`. Si el archivo no existe, el panel muestra valores de ejemplo. La telemetría de CPU sigue siendo ilustrativa.
- El selector «Camión» permite forzar el Compactador Estándar o de Alta Capacidad; en modo `Automático` se elige según la carga estimada de la ruta. La tolva solo aumenta al llegar a cada barrio: permanece congelada mientras el camión se desplaza entre paradas y nunca se llena sola al 100%. El botón «Simular Contenedor Lleno (100%)» es el único disparador manual de tolva llena para la unidad activa: la unidad afectada se desvía al Vertedero Municipal de Yacuiba a 28 km/h mientras la siguiente unidad disponible sale desde el Gobierno Autónomo para continuar las paradas restantes, también a 28 km/h, sin esperar a que la primera termine la descarga; si la unidad activa es `camion_3`, no hay relevo posterior. Si `camion_2` sufre un percance durante el relevo (botones «camion_2 · Motor» o «camion_2 · Pinchazo»), se detiene en el punto del incidente y `camion_3` sale desde el Gobierno Autónomo hacia ese punto para tomar la ruta pendiente. Cada relevo arranca con tolva al 0% y suma carga solo al llegar a cada barrio, calculada con el peso real de los residuos recogidos y la capacidad de la unidad; el crecimiento automático se limita al 99% para reservar el 100% al botón manual de contenedor lleno. La telemetría muestra la carga de las tres unidades y la unidad activa. Los incidentes se reportan primero en una alerta modal centrada con unidad, ubicación aproximada y acción operativa; después de una pausa visible o al cerrarla, la alerta se desplaza a la «Tabla de Problemas / Incidentes» de la columna derecha, que puede minimizarse o ampliarse. La tabla de paradas permanece limpia. Durante el recorrido, al atravesar semáforos simulados los camiones reducen la velocidad, se detienen brevemente y muestran el detalle de cruces y espera en la telemetría; esa espera se añade a los ETA restantes sin bloquear la simulación.

## 17. Estado del Hito 3

- [x] Paralelizar el algoritmo TSP con OpenMPI y OpenMP.
- [x] Distribuir la exploración de vecindarios 2-opt entre procesos MPI.
- [x] Calcular métricas de desempeño: `T1`, `Tp`, speedup y eficiencia.
- [x] Validar que la distancia paralela coincida con la referencia secuencial en distancia, tiempo y `tour_hash`.
- [x] Exportar `web/data/metricas_cluster.json` y consumirlo desde el panel web.
- [x] Compartir constantes, tipos y funciones geométricas en `src/common/tsp_common.h`.
- [x] Rechazar CSV mal formado, coordenadas inválidas, IDs duplicados y falta del depósito `id=0` con mensajes explícitos.
- [x] Registrar `convergio` para distinguir convergencia real del límite `MAX_PASSES`.
- [x] Añadir `scripts/bench_hito3.sh` y `scripts/bench_scaling.sh` para ejecutar barridos por `N`, `np` y `OMP_NUM_THREADS`.
- [x] Ejecutar barridos locales de escalabilidad fuerte y débil con verificación/hash en todas las corridas.
- [ ] Repetir el barrido en el clúster físico con varios nodos y documentar las gráficas finales del informe IEEE.

### Validación básica

```bash
make clean && make
./bin/tsp_seq data/puntos_yacuiba.csv web/data/ruta_resultado.json
mpirun --allow-run-as-root --oversubscribe -np 3 \
  ./bin/tsp_mpi data/puntos_yacuiba.csv web/data/metricas_cluster.json web/data/ruta_resultado.json
```

La ejecución de referencia produce `10.783978 km` y `132.88 min`. El JSON secuencial exporta `t1_segundos`, `convergio`, `tour_hash` y `tour_ids`; el JSON paralelo incluye además `tour_hash_referencia`, `hash_verificado` y `verificado=true` cuando distancia, tiempo y hash coinciden.

### Barrido de escalabilidad

Escalabilidad fuerte local:

```bash
EXEC_MODE=local SIZE_LIST=20,100,250 NP_LIST=1,2,3,4,6 OMP_LIST=1,2 REPEATS=2 \
  OUT_CSV=bench_scaling_resultados.csv \
  scripts/bench_scaling.sh
```

Escalabilidad débil controlada (`N` proporcional a `np`, 20 puntos por proceso):

```bash
EXEC_MODE=local SIZE_LIST=40,80,120 NP_LIST=1,2,4,6 OMP_LIST=1 REPEATS=2 \
  OUT_CSV=bench_weak_scaling_resultados.csv \
  scripts/bench_scaling.sh
```

El script genera instancias sintéticas deterministas para `N != 20` y conserva el CSV real para `N=20`. El modo clúster se activa con `EXEC_MODE=docker`:

```bash
EXEC_MODE=docker SIZE_LIST=20,100,250 NP_LIST=1,2,3,4,6 OMP_LIST=1,2 REPEATS=2 \
  MPIRUN_ARGS='--allow-run-as-root --hostfile /app/config/hostfile --map-by node --bind-to none --mca btl ^openib --oversubscribe' \
  OUT_CSV=bench_scaling_resultados.csv \
  scripts/bench_scaling.sh
```

Los CSV incluyen `t1_ms`, `tp_ms`, `speedup_vs_t1`, `speedup_vs_base`, eficiencias, `verificado`, `hash_verificado`, `convergio`, distancia y `tour_hash`.

Resultados locales principales:

- `N=100`, `np=2`, `OMP=1`: `T1=1.184 ms`, `Tp=2.302 ms`, `speedup_vs_base=1.85x`, eficiencia `92.5 %`.
- `N=250`, `np=2`, `OMP=1`: `T1=50.591 ms`, `Tp=29.675 ms`, `speedup_vs_base=1.60x`, eficiencia `80.0 %`.
- `N=250`, `np=1`, `OMP=2`: `Tp=30.491 ms`, `speedup_vs_base=1.56x`, eficiencia `77.9 %`.
- `N=20`: el arranque MPI domina; no hay ganancia real.
- `np >= 3` en local empeora por sobre suscripción del host; debe repetirse en el clúster real.
- Escalabilidad débil: con `N/worker=20`, `np=1` y `np=2` mantienen aproximadamente `100 %` y `99.5 %`; `np=4` y `np=6` caen por sobre suscripción.
- Las 84 corridas de los dos CSV terminaron con `verificado=true`, `hash_verificado=true` y `convergio=true`.

La comparación contra `T1` no debe usarse como speedup principal: `T1` mide solo el bloque de cómputo secuencial, mientras `Tp` incluye arranque MPI/OpenMP y comunicación. Para el informe se recomienda usar `speedup_vs_base` con `np=1`/`OMP=1` y presentar `speedup_vs_t1` solo como referencia complementaria.
