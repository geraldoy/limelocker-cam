# Clausula de Monitoramento por Camera - LGPD

## Termos de Servico - LimeLocker-Cam

### 1. Finalidade do Monitoramento

O sistema LimeLocker-Cam realiza captura automatizada de imagens nos armarios inteligentes com a exclusiva finalidade de:
- Registro de evidencias de acesso aos compartimentos (abertura e fechamento de portas)
- Protecao patrimonial dos pertences armazenados pelos usuarios
- Resolucao de disputas relacionadas a reservas e entregas

### 2. Base Legal (Art. 7, LGPD)

O tratamento de dados pessoais (imagens) e realizado com base no **legitimo interesse** do controlador (Art. 7, IX) para fins de seguranca patrimonial, conforme Art. 10 da LGPD.

### 3. Dados Coletados

- Imagens fotograficas (JPEG) capturadas automaticamente por sensores de movimento e eventos de porta
- Metadados: data/hora da captura, identificador do armario, identificador da reserva (quando aplicavel)
- **Nao sao coletados**: dados biometricos, reconhecimento facial, audio ou video continuo

### 4. Periodo de Retencao (Art. 16, LGPD)

As imagens sao armazenadas por um periodo maximo de **[30/60/90] dias** contados da data de captura, apos o qual sao **automaticamente e irrevogavelmente excluidas** do sistema.

### 5. Compartilhamento de Dados

As imagens sao acessiveis exclusivamente:
- Ao operador responsavel pela instalacao dos armarios
- Ao usuario titular da reserva, mediante solicitacao formal
- As autoridades competentes, mediante ordem judicial

### 6. Direitos do Titular (Art. 18, LGPD)

O titular dos dados tem direito a:
- **Confirmacao** da existencia de tratamento de seus dados
- **Acesso** as imagens capturadas durante sua reserva
- **Eliminacao** dos dados pessoais (observado o periodo de retencao legal)
- **Informacao** sobre o compartilhamento de dados

### 7. Controlador dos Dados

**Nome do Operador:** [NOME DO OPERADOR]
**CNPJ:** [CNPJ]
**Encarregado (DPO):** [NOME DO DPO]
**Contato:** [EMAIL/TELEFONE]

### 8. Medidas de Seguranca (Art. 46, LGPD)

- Criptografia TLS para transmissao de imagens
- Controle de acesso por autenticacao de operadores
- Politicas de seguranca em nivel de linha (RLS) no banco de dados
- Exclusao automatizada no prazo de retencao configurado
- Logs de auditoria de acesso as evidencias
