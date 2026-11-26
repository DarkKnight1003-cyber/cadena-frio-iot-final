FROM python:3.12-slim
WORKDIR /app
COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt
COPY registro.py simulador.py ./
CMD ["python", "-u", "registro.py"]
